#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <vector>
#include "QueueUsbPrinter.h"

static constexpr uint8_t MAP_COUNT = 10;
static constexpr uint8_t ACTION_NONE = 0;
static constexpr uint8_t ACTION_ISSUE_NORMAL = 1;
static constexpr uint8_t ACTION_ISSUE_PRIORITY = 2;
static constexpr uint8_t ACTION_CALL_NEXT = 3;
static constexpr uint8_t ACTION_RECALL = 4;
static constexpr uint8_t ACTION_RELOAD = 5;
static constexpr uint8_t ACTION_RECONNECT_PRINTER = 6;
static constexpr uint8_t ACTION_TEST_PRINT = 7;
static constexpr uint8_t ACTION_REPRINT_PAIRING = 8;
static constexpr uint8_t ACTION_OPEN_SETTINGS = 9;
static constexpr uint8_t ACTION_CLEAR_CACHE = 10;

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

struct ButtonMap {
  uint8_t pin = 0;
  uint8_t action = ACTION_NONE;
  String operatorId;
};

struct Settings {
  String server = "https://mdi.360bh.com.br";
  String wifiSsid;
  String wifiPassword;
  String emitterToken;
  String callerDeviceToken;
  String pairingCode;
  String callerActivationCode;
  String pairingExpiresAt;
  String printSince;
  String printedIds;
  String headerText;
  uint8_t labelSize = 4;
  uint16_t leftMarginDots = 0;
  uint8_t cutFeedDots = 40;
  ButtonMap buttons[MAP_COUNT];
} cfg;

struct QueueOperator {
  String id;
  String name;
  String desk;
};

static Preferences prefs;
static WebServer web(80);
static std::vector<QueueOperator> queueOperators;
static String emitterState = "Inicializando";
static String callerState = "Chamadas não vinculadas";
static String actionState = "Acesse 192.168.4.1 para configurar";
static bool callerEnabled = false;
static bool apiBusy = false;
static bool printedIdsChanged = false;
static String pendingPairingReceiptCode;
static uint32_t pendingPairingReceiptAt = 0;
static bool lastPressed[MAP_COUNT] = {};
static uint32_t lastPressAt[MAP_COUNT] = {};
static uint32_t lastEmitterPoll = 0;
static uint32_t lastCallerPoll = 0;
static uint32_t lastSpoolPoll = 0;
static uint32_t lastOperatorPoll = 0;

static bool validInputPin(uint8_t pin);

static const char* ACTION_IDS[] = {
  "none", "issue_normal", "issue_priority", "call_next", "recall_last",
  "reload", "reconnect_printer", "test_print", "reprint_pairing", "open_settings", "clear_cache"
};
static const char* ACTION_LABELS[] = {
  "Sem função", "Emitir senha normal", "Emitir senha preferencial", "Chamar próxima senha",
  "Repetir última chamada", "Atualizar conteúdo", "Reconectar impressora", "Testar impressão",
  "Reimprimir código de vínculo", "Abrir configurações", "Limpar cache e atualizar"
};

static String htmlEscape(const String& value) {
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

static void loadSettings() {
  prefs.begin("mdi360", true);
  cfg.server = prefs.getString("server", cfg.server);
  cfg.wifiSsid = prefs.getString("ssid", "");
  cfg.wifiPassword = prefs.getString("pass", "");
  // Migrate the credential used by the first ESP32 prototype so firmware
  // updates keep the already-paired emitter identity and do not create an orphan.
  cfg.emitterToken = prefs.getString("emToken", prefs.getString("token", ""));
  cfg.callerDeviceToken = prefs.getString("callToken", "");
  cfg.pairingCode = prefs.getString("pairCode", "");
  cfg.pairingExpiresAt = prefs.getString("pairExpiry", "");
  cfg.callerActivationCode = prefs.getString("callCode", "");
  cfg.printSince = prefs.getString("printSince", "");
  cfg.printedIds = prefs.getString("printedIds", "[]");
  cfg.headerText = prefs.getString("header", "");
  cfg.labelSize = prefs.getUChar("labelSize", 4);
  cfg.leftMarginDots = prefs.getUShort("leftMargin", 0);
  cfg.cutFeedDots = prefs.getUChar("cutFeed", 40);
  const bool hasNewMappings = prefs.isKey("pin0");
  cfg.buttons[0].pin = prefs.getUChar("pin0", prefs.getUChar("normal", 4));
  cfg.buttons[0].action = prefs.getUChar("act0", ACTION_ISSUE_NORMAL);
  cfg.buttons[1].pin = prefs.getUChar("pin1", prefs.getUChar("priority", 5));
  cfg.buttons[1].action = prefs.getUChar("act1", ACTION_ISSUE_PRIORITY);
  cfg.buttons[2].pin = prefs.getUChar("pin2", prefs.getUChar("call", 6));
  cfg.buttons[2].action = prefs.getUChar("act2", ACTION_CALL_NEXT);
  for (uint8_t i = 0; i < MAP_COUNT; ++i) {
    if (i >= 3) {
      cfg.buttons[i].pin = prefs.getUChar(("pin" + String(i)).c_str(), 0);
      cfg.buttons[i].action = prefs.getUChar(("act" + String(i)).c_str(), ACTION_NONE);
    }
    cfg.buttons[i].operatorId = prefs.getString(("op" + String(i)).c_str(), "");
  }
  prefs.end();
  if (!hasNewMappings) {
    // GPIO 25-27 from the old generic ESP32 defaults are not ESP32-S3 GPIOs;
    // move only those unsupported defaults to the safe S3 pins 4-6.
    if (!validInputPin(cfg.buttons[0].pin)) cfg.buttons[0].pin = 4;
    if (!validInputPin(cfg.buttons[1].pin)) cfg.buttons[1].pin = 5;
    if (!validInputPin(cfg.buttons[2].pin)) cfg.buttons[2].pin = 6;
  }
  cfg.labelSize = constrain(cfg.labelSize, 1, 8);
}

static void saveSettings() {
  prefs.begin("mdi360", false);
  prefs.putString("server", cfg.server);
  prefs.putString("ssid", cfg.wifiSsid);
  prefs.putString("pass", cfg.wifiPassword);
  prefs.putString("emToken", cfg.emitterToken);
  prefs.putString("callToken", cfg.callerDeviceToken);
  prefs.putString("pairCode", cfg.pairingCode);
  prefs.putString("pairExpiry", cfg.pairingExpiresAt);
  prefs.putString("callCode", cfg.callerActivationCode);
  prefs.putString("printSince", cfg.printSince);
  prefs.putString("printedIds", cfg.printedIds);
  prefs.putString("header", cfg.headerText);
  prefs.putUChar("labelSize", cfg.labelSize);
  prefs.putUShort("leftMargin", cfg.leftMarginDots);
  prefs.putUChar("cutFeed", cfg.cutFeedDots);
  for (uint8_t i = 0; i < MAP_COUNT; ++i) {
    prefs.putUChar(("pin" + String(i)).c_str(), cfg.buttons[i].pin);
    prefs.putUChar(("act" + String(i)).c_str(), cfg.buttons[i].action);
    prefs.putString(("op" + String(i)).c_str(), cfg.buttons[i].operatorId);
  }
  prefs.end();
}

static String urlEncode(const String& input) {
  String output;
  const char hex[] = "0123456789ABCDEF";
  for (uint16_t i = 0; i < input.length(); ++i) {
    const uint8_t c = static_cast<uint8_t>(input[i]);
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') output += static_cast<char>(c);
    else { output += '%'; output += hex[c >> 4]; output += hex[c & 0x0F]; }
  }
  return output;
}

static String apiRequest(const String& path, bool post, const String& body = "", const String& bearer = "") {
  if (WiFi.status() != WL_CONNECTED) return "";
  WiFiClientSecure client;
  client.setCACert(ROOT_CA);
  HTTPClient http;
  if (!http.begin(client, cfg.server + path)) return "";
  http.setTimeout(7000);
  http.addHeader("Accept", "application/json");
  if (bearer.length()) http.addHeader("Authorization", "Bearer " + bearer);
  if (post) http.addHeader("Content-Type", "application/json");
  const int code = post ? http.POST(body) : http.GET();
  const String response = code > 0 ? http.getString() : "";
  if (code < 200 || code >= 300) Serial0.printf("API %d em %s\n", code, path.c_str());
  http.end();
  return response;
}

static void pollEmitter() {
  if (apiBusy || WiFi.status() != WL_CONNECTED) return;
  apiBusy = true;
  if (!cfg.emitterToken.length()) {
    const String response = apiRequest("/api/public/emitter/register", true, "{}");
    JsonDocument result;
    if (!deserializeJson(result, response)) {
      cfg.emitterToken = result["emitterToken"] | "";
      cfg.pairingCode = result["pairingCode"] | "";
      cfg.pairingExpiresAt = result["expiresAt"] | "";
      if (cfg.pairingCode.length()) {
        pendingPairingReceiptCode = cfg.pairingCode;
        pendingPairingReceiptAt = millis();
      }
      if (cfg.emitterToken.length()) saveSettings();
    }
  }
  if (!cfg.emitterToken.length()) {
    emitterState = "Aguardando conexão com o MDI 360";
    apiBusy = false;
    return;
  }
  const String response = apiRequest("/api/public/emitter/status", false, "", cfg.emitterToken);
  JsonDocument result;
  if (deserializeJson(result, response)) {
    emitterState = "Sem resposta do servidor; tentando novamente";
    apiBusy = false;
    return;
  }
  const String state = result["state"] | "";
  if (state == "waiting") {
    const String code = result["pairingCode"] | cfg.pairingCode;
    if (code.length()) {
      if (code != cfg.pairingCode) {
        pendingPairingReceiptCode = code;
        pendingPairingReceiptAt = millis();
      }
      cfg.pairingCode = code;
      cfg.pairingExpiresAt = result["expiresAt"] | cfg.pairingExpiresAt;
      saveSettings();
    }
    emitterState = "Aguardando vínculo da fila no Studio";
  } else if (state == "linked") {
    emitterState = "Emissor vinculado e ativo";
  } else if (state == "suspended") {
    emitterState = "Fila suspensa no Studio";
  } else {
    emitterState = result["error"] | "Estado de emissor desconhecido";
  }
  apiBusy = false;
}

static void registerCallerDevice() {
  if (apiBusy || WiFi.status() != WL_CONNECTED) {
    callerState = "Conecte o ESP32 ao Wi-Fi antes de gerar o código";
    return;
  }
  if (cfg.callerDeviceToken.length()) {
    callerState = "Código de chamada existente: " + cfg.callerActivationCode + ". Confira os terminais no Studio.";
    return;
  }
  apiBusy = true;
  const String response = apiRequest("/api/public/player/register", true,
                                     "{\"appVersion\":\"mdi360-esp32-queue-v1\"}");
  JsonDocument result;
  if (!deserializeJson(result, response)) {
    cfg.callerDeviceToken = result["deviceToken"] | "";
    cfg.callerActivationCode = result["activationCode"] | "";
    if (cfg.callerDeviceToken.length()) {
      saveSettings();
      callerState = "Código para vincular chamadas: " + cfg.callerActivationCode;
    } else callerState = "O servidor não retornou um código de terminal";
  } else callerState = "Não foi possível registrar o modo chamador";
  apiBusy = false;
}

static void pollCallerDevice() {
  if (apiBusy || !cfg.callerDeviceToken.length() || WiFi.status() != WL_CONNECTED) return;
  apiBusy = true;
  const String response = apiRequest("/api/public/player/status", true, "{}", cfg.callerDeviceToken);
  JsonDocument result;
  if (deserializeJson(result, response)) {
    callerState = "Terminal de chamadas sem resposta";
    callerEnabled = false;
    apiBusy = false;
    return;
  }
  const String state = result["state"] | "";
  callerEnabled = false;
  if (state == "waiting") {
    cfg.callerActivationCode = result["activationCode"] | cfg.callerActivationCode;
    callerState = "Aguardando vínculo no Studio · código " + cfg.callerActivationCode;
  } else if (state == "linked") {
    JsonArrayConst modes = result["device"]["enabledModes"].as<JsonArrayConst>();
    for (JsonVariantConst mode : modes) if (mode.as<String>() == "caller") callerEnabled = true;
    callerState = callerEnabled ? "Terminal de chamadas vinculado" : "Vinculado; habilite ‘Chamar senhas’ no Studio";
    if (callerEnabled && millis() - lastOperatorPoll > 60000) {
      const String operatorsResponse = apiRequest("/api/public/queue/operators", false, "", cfg.callerDeviceToken);
      JsonDocument operatorsJson;
      if (!deserializeJson(operatorsJson, operatorsResponse)) {
        queueOperators.clear();
        JsonArrayConst rows = operatorsJson["operators"].as<JsonArrayConst>();
        for (JsonVariantConst row : rows) {
          QueueOperator op;
          op.id = row["id"] | "";
          op.name = row["name"] | "";
          op.desk = row["deskLabel"] | op.name;
          if (op.id.length()) queueOperators.push_back(op);
        }
        lastOperatorPoll = millis();
      }
    }
  } else if (result["state"].is<String>()) {
    callerState = "Terminal de chamadas: " + state;
  } else {
    callerState = "Aguardando estado do terminal de chamadas";
  }
  apiBusy = false;
}

static String normalizeReceiptText(String value) {
  value.replace("\\n", "\n");
  value.replace('|', '\n');
  return value;
}

static void appendCp1252(std::vector<uint8_t>& out, const String& text) {
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(text.c_str());
  for (size_t i = 0; i < text.length();) {
    uint32_t codepoint = bytes[i++];
    if (codepoint < 0x80) { out.push_back(static_cast<uint8_t>(codepoint)); continue; }
    if ((codepoint & 0xE0) == 0xC0 && i < text.length()) {
      codepoint = ((codepoint & 0x1F) << 6) | (bytes[i++] & 0x3F);
    } else if ((codepoint & 0xF0) == 0xE0 && i + 1 < text.length()) {
      codepoint = ((codepoint & 0x0F) << 12) | ((bytes[i] & 0x3F) << 6) | (bytes[i + 1] & 0x3F);
      i += 2;
    } else if ((codepoint & 0xF8) == 0xF0 && i + 2 < text.length()) {
      codepoint = '?';
      i += 3;
    }
    out.push_back(codepoint <= 0xFF ? static_cast<uint8_t>(codepoint) : static_cast<uint8_t>('?'));
  }
}

static std::vector<String> splitReceiptLines(String value) {
  value = normalizeReceiptText(value);
  std::vector<String> result;
  int start = 0;
  while (start <= value.length()) {
    int end = value.indexOf('\n', start);
    if (end < 0) end = value.length();
    String line = value.substring(start, end);
    line.trim();
    if (line.length()) result.push_back(line);
    if (end == value.length()) break;
    start = end + 1;
  }
  return result;
}

static void escPosText(std::vector<uint8_t>& out, const String& text) {
  appendCp1252(out, text);
  out.push_back(0x0A);
}

static String formatTicketDate(const String& raw) {
  if (raw.length() < 19) return raw;
  return raw.substring(8, 10) + "/" + raw.substring(5, 7) + "/" + raw.substring(0, 4) +
         " - " + raw.substring(11, 19);
}

static std::vector<uint8_t> buildTicket(const String& label, const String& kind,
                                        const String& sectorName, const String& issuedAt,
                                        const String& footerText) {
  std::vector<uint8_t> out;
  auto push = [&out](std::initializer_list<uint8_t> bytes) { out.insert(out.end(), bytes.begin(), bytes.end()); };
  push({0x1B, 0x40, 0x1B, 0x61, 0x01});
  // Preserve the Android ESC/POS builder's Epson NV-logo command.
  push({0x1D, 0x28, 0x4C, 0x06, 0x00, 0x30, 0x45, 0x20, 0x20, 0x01, 0x01});
  push({0x1B, 0x74, 0x10});
  constexpr int paperWidth = 576;
  const int printWidth = 576;
  const int left = constrain(cfg.leftMarginDots, 0, 65535) + (paperWidth - printWidth) / 2;
  push({0x1D, 0x4C, static_cast<uint8_t>(left & 0xFF), static_cast<uint8_t>((left >> 8) & 0xFF)});
  push({0x1D, 0x57, static_cast<uint8_t>(printWidth & 0xFF), static_cast<uint8_t>((printWidth >> 8) & 0xFF)});
  push({0x1B, 0x61, 0x01, 0x1B, 0x65, 0x05}); // Center; Android top feed = -5 lines.
  for (const String& line : splitReceiptLines(cfg.headerText)) {
    push({0x1B, 0x21, 0x08}); escPosText(out, line); push({0x1B, 0x21, 0x00});
  }
  if (sectorName.length()) escPosText(out, sectorName);
  escPosText(out, kind == "priority" ? "PREFERENCIAL" : "ATENDIMENTO NORMAL");
  const uint8_t size = constrain(cfg.labelSize, 1, 8) - 1;
  push({0x1D, 0x21, static_cast<uint8_t>((size << 4) | size)});
  escPosText(out, label);
  push({0x1D, 0x21, 0x00});
  if (issuedAt.length()) escPosText(out, formatTicketDate(issuedAt));
  for (const String& line : splitReceiptLines(footerText)) escPosText(out, line);
  const uint8_t cutFeed = cfg.cutFeedDots;
  if (cutFeed == 0) push({0x1D, 0x56, 0x01});
  else push({0x1D, 0x56, 0x41, cutFeed});
  return out;
}

static std::vector<uint8_t> buildPairingReceipt(const String& code, const String& expiresAt) {
  std::vector<uint8_t> out;
  auto push = [&out](std::initializer_list<uint8_t> bytes) { out.insert(out.end(), bytes.begin(), bytes.end()); };
  push({0x1B, 0x40, 0x1B, 0x61, 0x01});
  push({0x1B, 0x74, 0x10});
  for (const String& line : splitReceiptLines(cfg.headerText)) escPosText(out, line);
  push({0x1B, 0x21, 0x08}); escPosText(out, "MDI 360"); push({0x1B, 0x21, 0x00});
  escPosText(out, "CONFIGURACAO DO TOTEM");
  escPosText(out, "");
  escPosText(out, "Codigo de vinculacao:");
  push({0x1D, 0x21, 0x11}); escPosText(out, code); push({0x1D, 0x21, 0x00});
  escPosText(out, "");
  escPosText(out, "Informe este codigo no Studio.");
  escPosText(out, "Aguarde a confirmacao antes de usar.");
  if (expiresAt.length() >= 19) {
    escPosText(out, "Valido ate:");
    escPosText(out, formatTicketDate(expiresAt));
  }
  escPosText(out, "");
  if (cfg.cutFeedDots == 0) push({0x1D, 0x56, 0x01});
  else push({0x1D, 0x56, 0x41, cfg.cutFeedDots});
  return out;
}

static bool printBytes(const std::vector<uint8_t>& bytes) {
  if (!queueUsbPrinterConnected()) return false;
  return queueUsbPrinterWrite(bytes.data(), bytes.size());
}

static void printPendingPairingReceipt() {
  // Pairing codes are short-lived. Never auto-print one restored from NVS after
  // reboot; only print a code freshly received this boot, within its validity window.
  if (!pendingPairingReceiptCode.length() || !queueUsbPrinterConnected()) return;
  if (millis() - pendingPairingReceiptAt > 8UL * 60UL * 1000UL) {
    pendingPairingReceiptCode = "";
    return;
  }
  if (printBytes(buildPairingReceipt(pendingPairingReceiptCode, cfg.pairingExpiresAt))) {
    actionState = "Comprovante de pareamento enviado à impressora";
    pendingPairingReceiptCode = "";
  }
}

static String loadPrintedIdsJson() {
  return cfg.printedIds.length() ? cfg.printedIds : "[]";
}

static bool wasPrinted(const String& id) {
  JsonDocument ids;
  if (deserializeJson(ids, loadPrintedIdsJson())) return false;
  for (JsonVariant entry : ids.as<JsonArray>()) if (entry.as<String>() == id) return true;
  return false;
}

static void markPrinted(const String& id) {
  JsonDocument oldIds;
  deserializeJson(oldIds, loadPrintedIdsJson());
  JsonDocument next;
  JsonArray result = next.to<JsonArray>();
  for (JsonVariant entry : oldIds.as<JsonArray>()) {
    const String value = entry.as<String>();
    if (value != id) result.add(value);
  }
  result.add(id);
  while (result.size() > 40) result.remove(0);
  serializeJson(next, cfg.printedIds);
  prefs.putString("printedIds", cfg.printedIds);
}

static void pollPrintSpool() {
  if (apiBusy || !cfg.emitterToken.length() || WiFi.status() != WL_CONNECTED) return;
  apiBusy = true;
  String path = "/api/public/queue/print-spool";
  if (cfg.printSince.length()) path += "?since=" + urlEncode(cfg.printSince);
  const String response = apiRequest(path, false, "", cfg.emitterToken);
  JsonDocument spool;
  if (deserializeJson(spool, response) || !spool["serverTime"].is<String>()) {
    apiBusy = false;
    return;
  }
  const String serverTime = spool["serverTime"].as<String>();
  if (!cfg.printSince.length()) {
    cfg.printSince = serverTime;
    prefs.putString("printSince", cfg.printSince);
    apiBusy = false;
    return;
  }
  if (!queueUsbPrinterConnected()) {
    cfg.printSince = serverTime; // Tickets created while offline are never printed later.
    prefs.putString("printSince", cfg.printSince);
    apiBusy = false;
    return;
  }
  const String footer = spool["printerFooterText"] | "";
  JsonArrayConst tickets = spool["tickets"].as<JsonArrayConst>();
  bool allPrinted = true;
  for (JsonVariantConst ticket : tickets) {
    const String id = ticket["id"] | "";
    if (!id.length() || wasPrinted(id)) continue;
    const String label = ticket["label"] | "";
    const String kind = ticket["kind"] | "normal";
    const String sector = ticket["sectorName"] | "";
    const String issuedAt = ticket["issuedAt"] | "";
    const std::vector<uint8_t> bytes = buildTicket(label, kind, sector, issuedAt, footer);
    if (!printBytes(bytes)) {
      allPrinted = false;
      actionState = "Falha ao imprimir senha; ela será tentada novamente";
      break;
    }
    markPrinted(id);
    actionState = "Senha " + label + " impressa";
  }
  if (allPrinted) {
    cfg.printSince = serverTime;
    prefs.putString("printSince", cfg.printSince);
  }
  apiBusy = false;
}

static void issueTicket(bool priority) {
  if (apiBusy || WiFi.status() != WL_CONNECTED || !cfg.emitterToken.length()) {
    actionState = "Emissor sem conexão/vínculo; nenhuma senha emitida";
    return;
  }
  apiBusy = true;
  JsonDocument data;
  data["kind"] = priority ? "priority" : "normal";
  data["printEligible"] = queueUsbPrinterConnected();
  String body;
  serializeJson(data, body);
  const String response = apiRequest("/api/public/queue/issue", true, body, cfg.emitterToken);
  JsonDocument result;
  if (!deserializeJson(result, response) && result["ok"] == true) {
    const String label = result["ticket"]["label"] | "emitida";
    actionState = "Senha " + label + " gerada" +
                  (queueUsbPrinterConnected() ? " · aguardando impressão" : "");
  } else {
    actionState = "Falha na emissão; confira vínculo, fila e setor";
  }
  apiBusy = false;
}

static void callTicket(uint8_t action, const String& operatorId) {
  if (apiBusy || WiFi.status() != WL_CONNECTED || !callerEnabled || !cfg.callerDeviceToken.length()) {
    actionState = "Vincule também o terminal de chamadas e habilite Chamar senhas no Studio";
    return;
  }
  if (!operatorId.length()) {
    actionState = "Selecione o operador/guichê para este botão nas configurações";
    return;
  }
  apiBusy = true;
  JsonDocument data;
  data["action"] = action == ACTION_RECALL ? "repeat" : "next";
  data["operatorId"] = operatorId;
  String body;
  serializeJson(data, body);
  const String response = apiRequest("/api/public/queue/call", true, body, cfg.callerDeviceToken);
  JsonDocument result;
  if (!deserializeJson(result, response) && result["ok"] == true)
    actionState = action == ACTION_RECALL ? "Última chamada repetida" : "Senha chamada";
  else actionState = result["message"] | "Falha ao chamar senha";
  apiBusy = false;
}

static void executeAction(uint8_t action, const String& operatorId) {
  switch (action) {
    case ACTION_ISSUE_NORMAL: issueTicket(false); break;
    case ACTION_ISSUE_PRIORITY: issueTicket(true); break;
    case ACTION_CALL_NEXT: callTicket(action, operatorId); break;
    case ACTION_RECALL: callTicket(action, operatorId); break;
    case ACTION_RELOAD:
      pollEmitter(); pollCallerDevice(); actionState = "Estado atualizado"; break;
    case ACTION_RECONNECT_PRINTER:
      actionState = queueUsbPrinterConnected() ? "Impressora USB ESC/POS conectada" : "O USB Host reconecta automaticamente ao detectar a impressora";
      break;
    case ACTION_TEST_PRINT: {
      const auto bytes = buildTicket("TESTE", "normal", "Impressão MDI 360", "", "");
      actionState = printBytes(bytes) ? "Teste enviado à impressora" : "Impressora USB ESC/POS indisponível";
      break;
    }
    case ACTION_REPRINT_PAIRING: {
      if (!cfg.pairingCode.length()) { actionState = "Nenhum código de vínculo guardado"; break; }
      actionState = printBytes(buildPairingReceipt(cfg.pairingCode, cfg.pairingExpiresAt)) ? "Código de vínculo enviado à impressora" : "Impressora indisponível";
      break;
    }
    case ACTION_OPEN_SETTINGS: actionState = "Configurações em http://192.168.4.1"; break;
    case ACTION_CLEAR_CACHE: actionState = "Este emissor não mantém cache de mídia"; break;
    default: break;
  }
  Serial0.println(actionState);
}

static bool validInputPin(uint8_t pin) {
  // ESP32-S3 safe general-purpose GPIOs; excludes USB (19/20), strap (0/3/45/46)
  // and the common octal flash/PSRAM bus (26-37).
  return ((pin >= 1 && pin <= 2) || (pin >= 4 && pin <= 18) || pin == 21 ||
          (pin >= 38 && pin <= 44) || pin == 47 || pin == 48);
}

static void configureInputs() {
  for (uint8_t i = 0; i < MAP_COUNT; ++i) {
    if (validInputPin(cfg.buttons[i].pin)) pinMode(cfg.buttons[i].pin, INPUT_PULLUP);
  }
}

static String operatorOptions(const String& selected) {
  String html = F("<option value=''>Selecione operador/guichê</option>");
  for (const QueueOperator& op : queueOperators) {
    html += F("<option value='"); html += htmlEscape(op.id); html += '\'';
    if (op.id == selected) html += F(" selected");
    html += '>'; html += htmlEscape(op.name + " — " + op.desk); html += F("</option>");
  }
  return html;
}

static String actionOptions(uint8_t selected) {
  String html;
  for (uint8_t i = 0; i <= ACTION_CLEAR_CACHE; ++i) {
    html += F("<option value='"); html += String(i); html += '\'';
    if (selected == i) html += F(" selected");
    html += '>'; html += ACTION_LABELS[i]; html += F("</option>");
  }
  return html;
}

static String makePage() {
  String page = F("<!doctype html><html lang='pt-br'><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'><title>MDI 360 ESP32</title><style>body{font:16px system-ui;background:#0b1015;color:#eef4fa;max-width:760px;margin:20px auto;padding:14px}section{background:#151c24;border:1px solid #303a44;border-radius:14px;padding:18px;margin:12px 0}input,select,button,textarea{box-sizing:border-box;width:100%;padding:10px;margin:5px 0 10px;border-radius:8px;border:1px solid #38434e;background:#0b1015;color:white}button{background:#9be344;color:#101710;font-weight:700;cursor:pointer}.row{display:grid;grid-template-columns:1fr 1fr;gap:10px}.map{display:grid;grid-template-columns:70px minmax(120px,1fr) minmax(160px,1.4fr) minmax(180px,1.6fr);gap:8px;align-items:center;border-top:1px solid #303a44;padding:7px 0}small,.muted{color:#aab7c3}.state{color:#9be344}@media(max-width:600px){.row{grid-template-columns:1fr}.map{grid-template-columns:55px 1fr}.map select:nth-of-type(1){grid-column:1/3}.map select:nth-of-type(2){grid-column:1/3}}</style><h1>MDI 360 · Emissor ESP32-S3</h1><section><h2>Pareamento da fila</h2><p>Emissor: <b class='state' id='emitter'>");
  page += htmlEscape(emitterState);
  page += F("</b></p><p>Código do emissor: <strong style='font-size:2rem;letter-spacing:.2em'>");
  page += htmlEscape(cfg.pairingCode.length() ? cfg.pairingCode : "—");
  page += F("</strong></p><small>Esse é o código que você já vinculou no Studio. O token do emissor permanece guardado no ESP.</small></section><section><h2>Impressora térmica USB</h2><p id='printer' class='state'>");
  page += htmlEscape(queueUsbPrinterInfo());
  page += F("</p><button type='button' onclick=\"fetch('/test-print',{method:'POST'}).then(()=>location.reload())\">Testar impressão</button><button type='button' onclick=\"fetch('/reprint-pairing',{method:'POST'}).then(()=>location.reload())\">Reimprimir código do emissor</button><p><small>USB ESC/POS · papel 80 mm (576 dots), igual ao formato usado pelo Android.</small></p></section><section><h2>Chamadas e operadores (opcional)</h2><p class='state'>");
  page += htmlEscape(callerState);
  page += F("</p>");
  if (!cfg.callerDeviceToken.length()) page += F("<form method='post' action='/register-caller'><button>Gerar código para chamadas no Studio</button></form>");
  else {
    page += F("<p>Código do terminal chamador: <strong style='font-size:1.7rem;letter-spacing:.15em'>");
    page += htmlEscape(cfg.callerActivationCode.length() ? cfg.callerActivationCode : "VINCULADO");
    page += F("</strong></p><small>Vincule este segundo código em Terminais no Studio, habilite Chamar senhas e recarregue esta página para obter os operadores. Isso usa as APIs existentes; não altera o servidor.</small>");
  }
  page += F("</section><section><h2>Configurações de impressão</h2><form method='post' action='/save'><label>URL HTTPS do MDI<input name='server' value='");
  page += htmlEscape(cfg.server);
  page += F("' required></label><label>Wi-Fi do estabelecimento (SSID)<input name='ssid' value='");
  page += htmlEscape(cfg.wifiSsid);
  page += F("' required></label><label>Senha do Wi-Fi<input name='pass' type='password' value='");
  page += htmlEscape(cfg.wifiPassword);
  page += F("'></label><div class='row'><label>Tamanho da senha (1–8)<input name='labelSize' type='number' min='1' max='8' value='");
  page += String(cfg.labelSize);
  page += F("'></label><label>Margem esquerda (dots)<input name='leftMargin' type='number' min='0' max='65535' value='");
  page += String(cfg.leftMarginDots);
  page += F("'></label></div><div class='row'><label>Avanço até o corte (dots)<input name='cutFeed' type='number' min='0' max='255' value='");
  page += String(cfg.cutFeedDots);
  page += F("'></label><label>Cabeçalho do comprovante<input name='header' maxlength='120' value='");
  page += htmlEscape(cfg.headerText);
  page += F("'></label></div><h3>Mapeamento dos botões físicos</h3><p class='muted'>Até 10 entradas GPIO. Botões entre GPIO e GND. Para chamadas, escolha operador/guichê em cada mapeamento.</p>");
  for (uint8_t i = 0; i < MAP_COUNT; ++i) {
    page += F("<div class='map'><b>Entrada "); page += String(i + 1); page += F("</b><input aria-label='GPIO' name='pin"); page += String(i); page += F("' type='number' min='0' max='48' value='"); page += String(cfg.buttons[i].pin); page += F("'><select aria-label='Função' name='act"); page += String(i); page += F("'>"); page += actionOptions(cfg.buttons[i].action); page += F("</select><select aria-label='Operador/guichê' name='op"); page += String(i); page += F("'>"); page += operatorOptions(cfg.buttons[i].operatorId); page += F("</select></div>");
  }
  page += F("<button type='submit'>Salvar configuração</button></form><p><small>AP local: MDI360-ESP · senha inicial: mdi360setup · http://192.168.4.1</small></p></section><section><p>Estado: <span id='action'>");
  page += htmlEscape(actionState);
  page += F("</span></p></section></html>");
  return page;
}

static void setupWeb() {
  web.on("/", HTTP_GET, []() { web.send(200, "text/html; charset=utf-8", makePage()); });
  web.on("/status", HTTP_GET, []() {
    JsonDocument data;
    data["emitter"] = emitterState;
    data["caller"] = callerState;
    data["printer"] = queueUsbPrinterInfo();
    data["action"] = actionState;
    data["wifiConnected"] = WiFi.status() == WL_CONNECTED;
    String json; serializeJson(data, json);
    web.send(200, "application/json; charset=utf-8", json);
  });
  web.on("/register-caller", HTTP_POST, []() {
    registerCallerDevice();
    web.sendHeader("Location", "/"); web.send(303, "text/plain", "Código de chamadas solicitado");
  });
  web.on("/test-print", HTTP_POST, []() {
    const auto bytes = buildTicket("TESTE", "normal", "Impressão MDI 360", "", "");
    actionState = printBytes(bytes) ? "Teste enviado à impressora" : "Impressora USB ESC/POS indisponível";
    web.send(200, "application/json", String("{\"ok\":") + (actionState.startsWith("Teste") ? "true}" : "false}"));
  });
  web.on("/reprint-pairing", HTTP_POST, []() {
    const bool ok = cfg.pairingCode.length() && printBytes(buildPairingReceipt(cfg.pairingCode, cfg.pairingExpiresAt));
    actionState = ok ? "Código do emissor reimpresso" : "Código ou impressora indisponível";
    web.send(200, "application/json", String("{\"ok\":") + (ok ? "true}" : "false}"));
  });
  web.on("/save", HTTP_POST, []() {
    Settings next = cfg;
    next.server = web.arg("server");
    while (next.server.endsWith("/")) next.server.remove(next.server.length() - 1);
    next.wifiSsid = web.arg("ssid");
    next.wifiPassword = web.arg("pass");
    const int labelSize = web.arg("labelSize").toInt();
    const int leftMargin = web.arg("leftMargin").toInt();
    const int cutFeed = web.arg("cutFeed").toInt();
    next.headerText = web.arg("header");
    if (!next.server.startsWith("https://") || next.server.length() > 160 || !next.wifiSsid.length() ||
        labelSize < 1 || labelSize > 8 || leftMargin < 0 || leftMargin > 65535 ||
        cutFeed < 0 || cutFeed > 255 || next.headerText.length() > 120) {
      web.send(400, "text/plain; charset=utf-8", "Configuração inválida. Confira HTTPS, Wi-Fi e limites de impressão.");
      return;
    }
    bool usedPins[49] = {};
    for (uint8_t i = 0; i < MAP_COUNT; ++i) {
      const int pin = web.arg("pin" + String(i)).toInt();
      const int action = web.arg("act" + String(i)).toInt();
      const String operatorId = web.arg("op" + String(i));
      if (pin < 0 || pin > 48 || action < 0 || action > ACTION_CLEAR_CACHE ||
          (pin != 0 && !validInputPin(pin)) || (pin != 0 && usedPins[pin]) ||
          (action != ACTION_NONE && pin == 0) ||
          ((action == ACTION_CALL_NEXT || action == ACTION_RECALL) && operatorId.isEmpty())) {
        web.send(400, "text/plain; charset=utf-8", "Mapeamento inválido: GPIO repetido/inseguro, ação sem pino ou chamada sem operador.");
        return;
      }
      if (pin) usedPins[pin] = true;
      next.buttons[i].pin = pin;
      next.buttons[i].action = action;
      next.buttons[i].operatorId = operatorId;
    }
    next.labelSize = labelSize;
    next.leftMarginDots = leftMargin;
    next.cutFeedDots = cutFeed;
    cfg = next;
    saveSettings();
    configureInputs();
    WiFi.begin(cfg.wifiSsid, cfg.wifiPassword);
    actionState = "Configurações salvas";
    web.sendHeader("Location", "/"); web.send(303, "text/plain", "Configurações salvas");
  });
  web.onNotFound([]() { web.send(404, "text/plain", "Não encontrado"); });
  web.begin();
}

void setup() {
  Serial0.begin(115200);
  delay(250);
  loadSettings();
  configureInputs();
  const bool usbOk = queueUsbPrinterBegin();
  WiFi.mode(WIFI_AP_STA);
  const bool apOk = WiFi.softAP(AP_NAME, AP_PASSWORD);
  if (cfg.wifiSsid.length()) WiFi.begin(cfg.wifiSsid, cfg.wifiPassword);
  setupWeb();
  emitterState = cfg.emitterToken.length() ? "Restaurando vínculo da fila" : "Configure o Wi-Fi para obter código";
  Serial0.printf("USB host %s · AP %s · http://192.168.4.1\n", usbOk ? "pronto" : "falhou", apOk ? "iniciado" : "falhou");
}

void loop() {
  web.handleClient();
  const uint32_t now = millis();
  if (WiFi.status() == WL_CONNECTED) {
    if (!apiBusy && now - lastEmitterPoll >= 5000) { lastEmitterPoll = now; pollEmitter(); }
    if (!apiBusy && now - lastCallerPoll >= 12000) { lastCallerPoll = now; pollCallerDevice(); }
    if (!apiBusy && now - lastSpoolPoll >= 2500) { lastSpoolPoll = now; pollPrintSpool(); }
  } else {
    emitterState = "Conectando ao Wi-Fi do estabelecimento";
  }
  printPendingPairingReceipt();

  for (uint8_t i = 0; i < MAP_COUNT; ++i) {
    const uint8_t pin = cfg.buttons[i].pin;
    if (!pin || !validInputPin(pin) || cfg.buttons[i].action == ACTION_NONE) continue;
    const bool pressed = digitalRead(pin) == LOW;
    if (pressed && !lastPressed[i] && now - lastPressAt[i] >= 250) {
      lastPressAt[i] = now;
      executeAction(cfg.buttons[i].action, cfg.buttons[i].operatorId);
    }
    lastPressed[i] = pressed;
  }
  delay(3);
}
