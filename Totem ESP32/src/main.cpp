#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <NimBLEDevice.h>
#include "config.h"

static Config cfg;
static WebServer web(80);
static NimBLECharacteristic* bleConfig = nullptr;
static String pairingCode, statusText = "Inicializando";
static uint32_t lastPoll = 0;
static bool busy = false;
static uint32_t lastEdge[3] = {0, 0, 0};
static const uint8_t pins[3] = {25, 26, 27};

String esc(const String& in) {
  String out; for (char c : in) { if (c == '&') out += F("&amp;"); else if(c=='<')out+=F("&lt;");else if(c=='>')out+=F("&gt;");else if(c=='\"')out+=F("&quot;");else out+=c; } return out;
}

String httpRequest(const String& path, const String& method, const String& body = "") {
  if (WiFi.status() != WL_CONNECTED) return "";
  WiFiClientSecure client;
  client.setInsecure(); // Setup UI can replace this with pinned CA certificate.
  HTTPClient http;
  String url = cfg.server + path;
  if (!http.begin(client, url)) return "";
  http.setTimeout(7000);
  http.addHeader("Accept", "application/json");
  if (cfg.emitterToken.length()) http.addHeader("Authorization", "Bearer " + cfg.emitterToken);
  if (body.length()) http.addHeader("Content-Type", "application/json");
  int code = method == "POST" ? http.POST(body) : http.GET();
  String response = code > 0 ? http.getString() : "";
  if (code < 200 || code >= 300) Serial.printf("HTTP %d %s\n", code, path.c_str());
  http.end();
  return response;
}

void pairPoll() {
  if (WiFi.status() != WL_CONNECTED) { statusText = "Aguardando Wi-Fi"; return; }
  if (!cfg.emitterToken.length()) {
    String r = httpRequest("/api/public/emitter/register", "POST", "{}");
    JsonDocument d; if (deserializeJson(d, r)) { statusText="Falha ao registrar"; return; }
    cfg.emitterToken = d["emitterToken"] | "";
    pairingCode = d["pairingCode"] | "";
    if (cfg.emitterToken.length()) saveConfig(cfg);
    statusText = pairingCode.length() ? "Digite o código no Studio" : "Falha no pareamento";
  } else {
    String r = httpRequest("/api/public/emitter/status", "GET");
    JsonDocument d; if (deserializeJson(d, r)) { statusText="Reconectando ao servidor"; return; }
    String state = d["state"] | "";
    if (state == "waiting") { pairingCode = d["pairingCode"] | ""; statusText="Aguardando vínculo no Studio"; }
    else if (state == "linked") { pairingCode="VINCULADO"; statusText="Emissor vinculado"; }
    else if (state == "suspended") statusText="Fila suspensa";
    else if (d["code"] == "EMITTER_UNKNOWN" || d["code"] == "EMITTER_EXPIRED") { cfg.emitterToken=""; pairingCode=""; saveConfig(cfg); }
  }
  if (bleConfig) bleConfig->setValue((statusText + " | " + pairingCode).c_str());
}

String page() {
  String s=F("<!doctype html><html lang='pt-br'><meta name='viewport' content='width=device-width,initial-scale=1'><meta charset='utf-8'><title>Totem ESP32</title><style>body{font:16px system-ui;background:#0b1015;color:#eef4fa;max-width:620px;margin:24px auto;padding:16px}section{background:#151c24;border:1px solid #303a44;border-radius:14px;padding:20px}input,button{box-sizing:border-box;width:100%;padding:12px;margin:7px 0;border-radius:8px;border:1px solid #38434e;background:#0b1015;color:white}button{background:#9be344;color:#101710;font-weight:700}small{color:#aab7c3}.row{display:grid;grid-template-columns:1fr 1fr;gap:12px}@media(max-width:500px){.row{grid-template-columns:1fr}}</style><section><h1>MDI 360 · Emissor ESP32</h1><p>Status: <b>");
  s+=esc(statusText)+F("</b></p><p>Código de pareamento: <strong style='font-size:2rem;letter-spacing:.2em'>"); s+=esc(pairingCode); s+=F("</strong></p><small>No Studio, associe o código como emissor web/terminal de senhas.</small><form method='post' action='/save'><label>Servidor HTTPS</label><input name='server' value='");s+=esc(cfg.server);s+=F("'><label>Wi-Fi do estabelecimento</label><input name='ssid' required value='");s+=esc(cfg.wifiSsid);s+=F("'><label>Senha Wi-Fi</label><input name='pass' type='password' value='");s+=esc(cfg.wifiPassword);s+=F("'><div class='row'><label>GPIO senha normal<input name='normal' type='number' min='0' max='39' value='");s+=String(cfg.normalPin);s+=F("'></label><label>GPIO preferencial<input name='priority' type='number' min='0' max='39' value='");s+=String(cfg.priorityPin);s+=F("'></label></div><label>GPIO chamar próxima<input name='call' type='number' min='0' max='39' value='");s+=String(cfg.callPin);s+=F("'></label><button>Salvar e reiniciar Wi-Fi</button></form><p><small>AP local: MDI360-ESP · senha padrão impressa na etiqueta do dispositivo; Bluetooth BLE: serviço MDI360-SETUP.</small></p></section></html>"); return s;
}

void startBle() {
  NimBLEDevice::init("MDI360-ESP");
  NimBLEServer* server=NimBLEDevice::createServer();
  NimBLEService* service=server->createService("9e200001-4c5a-4c3b-9f11-360b00000001");
  bleConfig=service->createCharacteristic("9e200002-4c5a-4c3b-9f11-360b00000001", NIMBLE_PROPERTY::READ|NIMBLE_PROPERTY::WRITE|NIMBLE_PROPERTY::NOTIFY);
  bleConfig->setValue("Conecte ao AP MDI360-ESP e configure em 192.168.4.1");
  service->start(); NimBLEAdvertising* adv=NimBLEDevice::getAdvertising(); adv->addServiceUUID(service->getUUID()); adv->start();
}

void setupWeb() {
  web.on("/", HTTP_GET, [](){ web.send(200,"text/html; charset=utf-8",page()); });
  web.on("/status", HTTP_GET, [](){ JsonDocument d; d["status"]=statusText;d["pairingCode"]=pairingCode;d["wifi"]=WiFi.status()==WL_CONNECTED;String out;serializeJson(d,out);web.send(200,"application/json",out); });
  web.on("/save", HTTP_POST, [](){
    String ssid=web.arg("ssid"), server=web.arg("server");
    if (!ssid.length() || !server.startsWith("https://") || server.length()>160) { web.send(400,"text/plain","Wi-Fi/URL inválidos");return; }
    cfg.server=server;cfg.wifiSsid=ssid;cfg.wifiPassword=web.arg("pass");
    cfg.normalPin=constrain(web.arg("normal").toInt(),0,39);cfg.priorityPin=constrain(web.arg("priority").toInt(),0,39);cfg.callPin=constrain(web.arg("call").toInt(),0,39);
    if(cfg.normalPin==cfg.priorityPin||cfg.normalPin==cfg.callPin||cfg.priorityPin==cfg.callPin){web.send(400,"text/plain","Cada botão precisa de um GPIO diferente.");return;}
    saveConfig(cfg);web.send(200,"text/html","<meta charset='utf-8'><p>Configuração salva. Conectando ao Wi-Fi...</p><a href='/'>Voltar</a>");WiFi.begin(cfg.wifiSsid,cfg.wifiPassword);
  });
  web.begin();
}

void sendIssue(bool priority) {
  if (busy || pairingCode != "VINCULADO") { statusText="Emissor ainda não vinculado";return; }
  busy=true;statusText="Gerando senha...";
  JsonDocument d;d["kind"]=priority?"priority":"normal";d["printEligible"]=false;String body;serializeJson(d,body);
  String response=httpRequest("/api/public/queue/issue","POST",body);
  JsonDocument result;if(!deserializeJson(result,response)&&bool(result["ok"])) statusText=String("Senha ")+String((const char*)(result["ticket"]["label"]|"emitida"));else statusText="Falha ao emitir (confira vínculo/fila)";
  busy=false;
}

void sendCall() {
  // Current MDI endpoint /api/public/queue/call accepts a player device token,
  // not an emitter token. Never pretend this action succeeded on firmware-only setup.
  statusText="Chamada indisponível: servidor exige token de terminal Android";
}

void setup() {
  Serial.begin(115200);cfg=loadConfig();
  pinMode(cfg.normalPin,INPUT_PULLUP);pinMode(cfg.priorityPin,INPUT_PULLUP);pinMode(cfg.callPin,INPUT_PULLUP);
  WiFi.mode(WIFI_AP_STA);WiFi.softAP("MDI360-ESP","mdi360setup");
  if(cfg.configured()) WiFi.begin(cfg.wifiSsid,cfg.wifiPassword);
  setupWeb();startBle();statusText="Configure em 192.168.4.1";
}

void loop() {
  web.handleClient();
  if(WiFi.status()==WL_CONNECTED && millis()-lastPoll>3000){lastPoll=millis();pairPoll();}
  const uint8_t configuredPins[3]={cfg.normalPin,cfg.priorityPin,cfg.callPin};
  for(int i=0;i<3;i++) if(digitalRead(configuredPins[i])==LOW && millis()-lastEdge[i]>450){lastEdge[i]=millis();if(i==0)sendIssue(false);else if(i==1)sendIssue(true);else sendCall();}
  delay(4);
}
