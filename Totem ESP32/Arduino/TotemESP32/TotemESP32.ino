#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <ArduinoJson.h>

// ESP32-S3-N16R8 reference pins. Check the exact carrier-board pinout before wiring.
static constexpr uint8_t PIN_NORMAL_DEFAULT = 4;
static constexpr uint8_t PIN_PRIORITY_DEFAULT = 5;
static constexpr uint8_t PIN_CALL_DEFAULT = 6;
static constexpr char AP_NAME[] = "MDI360-ESP";
static constexpr char AP_PASSWORD[] = "mdi360setup";
static constexpr char ROOT_CA[] PROGMEM = R"CERT(
-----BEGIN CERTIFICATE-----
MIICCTCCAY6gAwIBAgINAgPlwGjvYxqccpBQUjAKBggqhkjOPQQDAzBHMQswCQYD
VQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2VzIExMQzEUMBIG
A1UEAxMLR1RTIFJvb3QgUjQwHhcNMTYwNjIyMDAwMDAwWhcNMzYwNjIyMDAwMDAw
WjBHMQswCQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2Vz
IExMQzEUMBIGA1UEAxMLR1RTIFJvb3QgUjQwdjAQBgcqhkjOPQIBBgUrgQQAIgNi
AATzdHOnaItgrkO4NcWBMHtLSZ37wWHO5t5GvWvVYRg1rkDdc/eJkTBa6zzuhXyi
QHY7qca4R9gq55KRanPpsXI5nymfopjTX15YhmUPoYRlBtHci8nHc8iMai/lxKvR
HYqjQjBAMA4GA1UdDwEB/wQEAwIBhjAPBgNVHRMBAf8EBTADAQH/MB0GA1UdDgQW
BBSATNbrdP9JNqPV2Py1PsVq8JQdjDAKBggqhkjOPQQDAwNpADBmAjEA6ED/g94D
9J+uHXqnLrmvT/aDHQ4thQEd0dlq7A/Cr8deVl5c1RxYIigL9zC2L7F8AjEA8GE8
p/SgguMh1YQdc4acLa/KNJvxn7kjNuK8YAOdgLOaVsjh4rsUecrNIdSUtUlD
-----END CERTIFICATE-----
)CERT";

struct Settings {
  String server = "https://mdi.360bh.com.br";
  String ssid;
  String wifiPassword;
  String token;
  uint8_t pinNormal = PIN_NORMAL_DEFAULT;
  uint8_t pinPriority = PIN_PRIORITY_DEFAULT;
  uint8_t pinCall = PIN_CALL_DEFAULT;
} cfg;

WebServer web(80);
Preferences prefs;
String pairingCode;
String statusText = "Inicializando";
uint32_t lastPollAt = 0;
bool requestBusy = false;
bool lastPressed[3] = {false, false, false};
uint32_t lastPressAt[3] = {0, 0, 0};

String htmlEscape(const String& value) {
  String out;
  for (char c : value) {
    if (c == '&') out += F("&amp;");
    else if (c == '<') out += F("&lt;");
    else if (c == '>') out += F("&gt;");
    else if (c == '\"') out += F("&quot;");
    else if (c == '\'') out += F("&#39;");
    else out += c;
  }
  return out;
}

void loadSettings() {
  prefs.begin("mdi360", true);
  cfg.server = prefs.getString("server", cfg.server);
  cfg.ssid = prefs.getString("ssid", "");
  cfg.wifiPassword = prefs.getString("pass", "");
  cfg.token = prefs.getString("token", "");
  cfg.pinNormal = prefs.getUChar("normal", PIN_NORMAL_DEFAULT);
  cfg.pinPriority = prefs.getUChar("priority", PIN_PRIORITY_DEFAULT);
  cfg.pinCall = prefs.getUChar("call", PIN_CALL_DEFAULT);
  prefs.end();
}

void saveSettings() {
  prefs.begin("mdi360", false);
  prefs.putString("server", cfg.server);
  prefs.putString("ssid", cfg.ssid);
  prefs.putString("pass", cfg.wifiPassword);
  prefs.putString("token", cfg.token);
  prefs.putUChar("normal", cfg.pinNormal);
  prefs.putUChar("priority", cfg.pinPriority);
  prefs.putUChar("call", cfg.pinCall);
  prefs.end();
}

String apiRequest(const String& path, bool post, const String& body = "") {
  if (WiFi.status() != WL_CONNECTED) return "";
  WiFiClientSecure client;
  client.setCACert(ROOT_CA);
  HTTPClient http;
  String url = cfg.server + path;
  if (!http.begin(client, url)) return "";
  http.setTimeout(6000);
  http.addHeader("Accept", "application/json");
  if (cfg.token.length()) http.addHeader("Authorization", "Bearer " + cfg.token);
  if (post) http.addHeader("Content-Type", "application/json");
  const int code = post ? http.POST(body) : http.GET();
  String response = code > 0 ? http.getString() : "";
  if (code < 200 || code >= 300) Serial.printf("API %d em %s\n", code, path.c_str());
  http.end();
  return response;
}

void pollPairing() {
  if (WiFi.status() != WL_CONNECTED) {
    statusText = "Conectando ao Wi-Fi";
    return;
  }

  if (!cfg.token.length()) {
    JsonDocument empty;
    String body;
    serializeJson(empty, body);
    const String response = apiRequest("/api/public/emitter/register", true, body);
    JsonDocument result;
    if (deserializeJson(result, response)) {
      statusText = "Falha ao registrar no MDI 360";
      return;
    }
    cfg.token = result["emitterToken"] | "";
    pairingCode = result["pairingCode"] | "";
    if (cfg.token.length()) saveSettings();
    statusText = cfg.token.length() ? "Informe o código no Studio" : "Não foi possível registrar";
  } else {
    const String response = apiRequest("/api/public/emitter/status", false);
    JsonDocument result;
    if (deserializeJson(result, response)) {
      statusText = "Sem resposta do servidor; tentando novamente";
      return;
    }
    const String state = result["state"] | "";
    if (state == "waiting") {
      pairingCode = result["pairingCode"] | "";
      statusText = "Aguardando vínculo no Studio";
    } else if (state == "linked") {
      pairingCode = "VINCULADO";
      statusText = "Emissor vinculado e pronto";
    } else if (state == "suspended") {
      statusText = "Fila suspensa no Studio";
    } else {
      statusText = state.length() ? "Estado: " + state : "Aguardando confirmação do vínculo";
    }
  }
  Serial.printf("%s | Código: %s\n", statusText.c_str(), pairingCode.c_str());
}

String makePage() {
  String page = F("<!doctype html><html lang='pt-br'><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'><title>MDI 360 ESP32</title><style>body{font:16px system-ui;background:#0b1015;color:#eef4fa;max-width:650px;margin:24px auto;padding:16px}section{background:#151c24;border:1px solid #303a44;border-radius:14px;padding:20px}input,button{box-sizing:border-box;width:100%;padding:12px;margin:7px 0;border-radius:8px;border:1px solid #38434e;background:#0b1015;color:white}button{background:#9be344;color:#101710;font-weight:700}.row{display:grid;grid-template-columns:1fr 1fr;gap:12px}small{color:#aab7c3}.code{font-size:2rem;letter-spacing:.2em;color:#9be344}@media(max-width:520px){.row{grid-template-columns:1fr}}</style><section><h1>MDI 360 · Emissor ESP32-S3</h1><p>Status: <b>");
  page += htmlEscape(statusText);
  page += F("</b></p><p>Código de pareamento:<br><strong class='code'>");
  page += htmlEscape(pairingCode.length() ? pairingCode : "—");
  page += F("</strong></p><form method='post' action='/save'><label>Servidor MDI 360<input name='server' value='");
  page += htmlEscape(cfg.server);
  page += F("' required></label><label>Wi-Fi do estabelecimento (SSID)<input name='ssid' value='");
  page += htmlEscape(cfg.ssid);
  page += F("' required></label><label>Senha do Wi-Fi<input name='pass' type='password' value='");
  page += htmlEscape(cfg.wifiPassword);
  page += F("'></label><div class='row'><label>GPIO senha normal<input name='normal' type='number' min='1' max='48' value='");
  page += String(cfg.pinNormal);
  page += F("'></label><label>GPIO preferencial<input name='priority' type='number' min='1' max='48' value='");
  page += String(cfg.pinPriority);
  page += F("'></label></div><label>GPIO chamar senha<input name='call' type='number' min='1' max='48' value='");
  page += String(cfg.pinCall);
  page += F("'></label><button type='submit'>Salvar configuração</button></form><p><small>Botões ligam o GPIO configurado ao GND. Padrão S3: GPIO 4, 5 e 6. Confira o pinout da sua placa antes de conectar.</small></p><p><small>AP: MDI360-ESP · senha: mdi360setup · endereço: http://192.168.4.1</small></p></section></html>");
  return page;
}

bool validInputPin(uint8_t pin) {
  // Conservative ESP32-S3 set: avoid USB, boot-strapping and flash/PSRAM pins.
  return (pin >= 1 && pin <= 18) || pin == 21 || (pin >= 38 && pin <= 48);
}

void configureInputs() {
  pinMode(cfg.pinNormal, INPUT_PULLUP);
  pinMode(cfg.pinPriority, INPUT_PULLUP);
  pinMode(cfg.pinCall, INPUT_PULLUP);
}

void startWeb() {
  web.on("/", HTTP_GET, []() { web.send(200, "text/html; charset=utf-8", makePage()); });
  web.on("/status", HTTP_GET, []() {
    JsonDocument result;
    result["status"] = statusText;
    result["pairingCode"] = pairingCode;
    result["wifiConnected"] = WiFi.status() == WL_CONNECTED;
    String json;
    serializeJson(result, json);
    web.send(200, "application/json", json);
  });
  web.on("/save", HTTP_POST, []() {
    const String server = web.arg("server");
    const String ssid = web.arg("ssid");
    const int normal = web.arg("normal").toInt();
    const int priority = web.arg("priority").toInt();
    const int call = web.arg("call").toInt();
    if (!server.startsWith("https://") || server.length() > 160 || !ssid.length() ||
        normal < 0 || normal > 48 || priority < 0 || priority > 48 || call < 0 || call > 48 ||
        !validInputPin(normal) || !validInputPin(priority) || !validInputPin(call)) {
      web.send(400, "text/plain; charset=utf-8", "Dados inválidos. Use HTTPS e GPIOs seguros do ESP32-S3.");
      return;
    }
    if (normal == priority || normal == call || priority == call) {
      web.send(400, "text/plain; charset=utf-8", "Cada botão precisa de um GPIO diferente.");
      return;
    }
    cfg.server = server;
    while (cfg.server.endsWith("/")) cfg.server.remove(cfg.server.length() - 1);
    cfg.ssid = ssid;
    cfg.wifiPassword = web.arg("pass");
    cfg.pinNormal = normal;
    cfg.pinPriority = priority;
    cfg.pinCall = call;
    saveSettings();
    configureInputs();
    WiFi.begin(cfg.ssid, cfg.wifiPassword);
    statusText = "Configuração salva; conectando ao Wi-Fi";
    web.send(200, "text/html; charset=utf-8", "<meta charset='utf-8'><p>Configuração salva. O ESP32 está conectando à rede.</p><a href='/'>Voltar</a>");
  });
  web.onNotFound([]() { web.send(404, "text/plain", "Não encontrado"); });
  web.begin();
}

void issueTicket(bool priority) {
  if (requestBusy) return;
  if (pairingCode != "VINCULADO") {
    statusText = "Vincule o emissor no Studio antes de emitir";
    return;
  }
  if (WiFi.status() != WL_CONNECTED) {
    statusText = "Sem Wi-Fi; senha não enviada";
    return;
  }
  requestBusy = true;
  statusText = "Gerando senha...";
  JsonDocument bodyJson;
  bodyJson["kind"] = priority ? "priority" : "normal";
  bodyJson["printEligible"] = false;
  String body;
  serializeJson(bodyJson, body);
  const String response = apiRequest("/api/public/queue/issue", true, body);
  JsonDocument result;
  if (!deserializeJson(result, response) && bool(result["ok"])) {
    const char* label = result["ticket"]["label"] | "Senha emitida";
    statusText = String("Emitida: ") + label;
  } else {
    statusText = "Falha na emissão; confira o vínculo e a fila";
  }
  Serial.println(statusText);
  requestBusy = false;
}

void callNext() {
  // The current MDI endpoint requires a linked Android player token, not an emitter token.
  statusText = "Chamada ainda não habilitada para ESP32 no servidor";
  Serial.println(statusText);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  loadSettings();
  configureInputs();
  WiFi.mode(WIFI_AP_STA);
  const bool apStarted = WiFi.softAP(AP_NAME, AP_PASSWORD);
  Serial.printf("AP %s: %s | Configure em http://192.168.4.1\n", AP_NAME, apStarted ? "iniciado" : "falhou");
  if (cfg.ssid.length()) WiFi.begin(cfg.ssid, cfg.wifiPassword);
  startWeb();
  statusText = "Acesse 192.168.4.1 para configurar";
}

void loop() {
  web.handleClient();
  if (millis() - lastPollAt >= 4000) {
    lastPollAt = millis();
    pollPairing();
  }

  const uint8_t configuredPins[] = {cfg.pinNormal, cfg.pinPriority, cfg.pinCall};
  for (uint8_t i = 0; i < 3; ++i) {
    const bool pressed = digitalRead(configuredPins[i]) == LOW;
    if (pressed && !lastPressed[i] && millis() - lastPressAt[i] >= 250) {
      lastPressAt[i] = millis();
      if (i == 0) issueTicket(false);
      else if (i == 1) issueTicket(true);
      else callNext();
    }
    lastPressed[i] = pressed;
  }
  delay(3);
}
