
// main.ino - JBD BMS Reader using NimBLE (Lower Power Consumption)

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <WiFi.h>
#include <HTTPClient.h>



// === Configuraci�n WiFi ===
const char* ssid     = "Mi";
const char* password = "11223344";

// == Server
const char* serverUrl = "http://10.251.42.69:8000/api/log_bms"; // Cambia por tu IP o dominio


// JBD UUIDs
static const char* SERVICE_UUID    = "0000ff00-0000-1000-8000-00805f9b34fb";
static const char* CHAR_WRITE_UUID = "0000ff02-0000-1000-8000-00805f9b34fb";
static const char* CHAR_NOTIFY_UUID= "0000ff01-0000-1000-8000-00805f9b34fb";

// Commands
static const uint8_t CMD_BASIC[] = {0xDD, 0xA5, 0x03, 0x00, 0xFF, 0xFD, 0x77};
static const uint8_t CMD_CELLS[] = {0xDD, 0xA5, 0x04, 0x00, 0xFF, 0xFC, 0x77};
static const uint8_t CMD_HW[]    = {0xDD, 0xA5, 0x05, 0x00, 0xFF, 0xFB, 0x77};

// BMS MAC: a5:c2:37:56:e9:36 
static uint8_t JBD_BMS_ADDR[6] = {0xA5, 0xC2, 0x37, 0x56, 0xE9, 0x36};


static NimBLERemoteCharacteristic* pWriteChar = nullptr;
static NimBLERemoteCharacteristic* pNotifyChar = nullptr;
static NimBLEClient* pClient = nullptr;
static bool connected = false;
static std::vector<uint8_t> notifyData;

// Variables globales para datos (para logging)
float packVoltage = 0;
float packCurrent = 0;
float remainingAh = 0;
uint8_t soc = 0;
float temps[4] = {0};
uint8_t cellCount = 0;
float cellVoltages[16] = {0};
unsigned long lastNotifyTime = 0;
unsigned long serverLastSend = 0;

static void notifyCallback(NimBLERemoteCharacteristic* pChar,
                           uint8_t* pData, size_t length, bool isNotify) {
  notifyData.insert(notifyData.end(), pData, pData + length);

  if (!notifyData.empty() && notifyData.back() == 0x77) {
    uint8_t cmd = notifyData[1];
    if (cmd == 0x03) parseBasic(notifyData);
    else if (cmd == 0x04) parseCells(notifyData);
    else if (cmd == 0x05) parseHw(notifyData);
    notifyData.clear();
    lastNotifyTime = millis();
  }
  else {
    Serial.println("Waiting for more data...");
  }  
  
}
void parseBasic(const std::vector<uint8_t>& data) {
  if (data.size() < 33 || data[0] != 0xDD || data[1] != 0x03) return;

  uint16_t voltage = (data[4] << 8) | data[5];
  int16_t current  = (data[6] << 8) | data[7];
  uint16_t remain  = (data[8] << 8) | data[9];
  uint8_t rsoc     = data[23];
  uint8_t ntc_cnt  = data[26];

  // === GUARDAR EN VARIABLES GLOBALES ===
  packVoltage = voltage / 100.0f;
  packCurrent = current / 100.0f;
  remainingAh = remain / 100.0f;
  soc = rsoc;

  // Limpiar temps previos
  for (int i = 0; i < 4; i++) temps[i] = 0.0;

  for (uint8_t i = 0; i < ntc_cnt && i < 4; i++) {
    uint16_t raw = (data[27 + 2*i] << 8) | data[27 + 2*i + 1];
    temps[i] = (raw - 2731) / 10.0f;
  }

  Serial.println("=== Basic Info ===");
  Serial.printf("Pack Voltage:     %.2f V\n", packVoltage);
  Serial.printf("Current:          %.2f A %s\n", abs(packCurrent),
                packCurrent >= 0 ? "(charging)" : "(discharging)");
  Serial.printf("Remaining Cap.:   %.2f Ah\n", remainingAh);
  Serial.printf("SoC:              %d%%\n", soc);

  for (uint8_t i = 0; i < ntc_cnt && i < 4; i++) {
    Serial.printf("Temp %d:           %.1f �C\n", i + 1, temps[i]);
  }
  Serial.println();
}

void parseCells(const std::vector<uint8_t>& data) {
  if (data.size() < 10 || data[0] != 0xDD || data[1] != 0x04) return;

  uint8_t payload_len = data[3];
  cellCount = payload_len / 2;

  // === GUARDAR VOLTAJES DE CELDAS EN ARRAY GLOBAL ===
  for (uint8_t i = 0; i < cellCount && i < 16; i++) {

    uint16_t mv = (data[4 + 2*i] << 8) | data[4 + 2*i + 1];
    cellVoltages[i] = mv / 1000.0f;
  }

  Serial.printf("Cell Voltages (%d cells): ", cellCount);
  for (uint8_t i = 0; i < cellCount; i++) {
    Serial.printf("%.3fV ", cellVoltages[i]);
  }
  sendToServer();
  Serial.println("\n");
}

void connectWiFi() {
  Serial.print("Conectando a WiFi ");
  Serial.print(ssid);
  WiFi.begin(ssid, password);
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi conectado!");
    Serial.print("IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\nNo se pudo conectar a WiFi");
  }
}
void parseHw(const std::vector<uint8_t>& data) {
  if (data.size() < 10 || data[0] != 0xDD || data[1] != 0x05) return;
  std::string name(data.begin() + 4, data.begin() + 4 + data[3]);
  Serial.printf("Device Name: %s\n==================\n", name.c_str());
}

void sendToServer() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi no conectado");
    return;
  }

  HTTPClient http;
  http.begin(serverUrl);
  http.addHeader("Content-Type", "application/json");

  // Construye JSON manualmente (ESP32 no tiene JSON lib por defecto, usa ArduinoJson si instalas)
  String json = "{";
  json += "\"pack_voltage\":" + String(packVoltage, 2) + ",";
  json += "\"pack_current\":" + String(packCurrent, 2) + ",";
  json += "\"remaining_capacity\":" + String(remainingAh, 2) + ",";
  json += "\"soc\":" + String(soc) + ",";
  json += "\"temperatures\":[";
  for (int i = 0; i < 4; i++) {
    if (i > 0) json += ",";
    json += String(temps[i], 1);
  }
  json += "],";
  json += "\"cell_voltages\":[";
  for (uint8_t i = 0; i < cellCount; i++) {
    if (i > 0) json += ",";
    json += String(cellVoltages[i], 3);
  }
  json += "],";
  json += "\"device_name\":\"JBD BMS\"";  // O usa el nombre real si lo tienes
  json += "}";

  int httpCode = http.POST(json);
  if (httpCode > 0) {
    Serial.printf("Datos enviados: %d\n", httpCode);
  } else {
    Serial.println("Error enviando POST");
  }
  http.end();
  serverLastSend = millis();
}

bool connectToBMS() {
  Serial.println("Connecting to JBD BMS...");

  pClient = NimBLEDevice::createClient();
  NimBLEAddress address(JBD_BMS_ADDR, BLE_ADDR_PUBLIC);

  if (!pClient->connect(address)) {
    Serial.println("Connection failed");
    return false;
  }

  Serial.println("Connected!");

  NimBLERemoteService* pService = pClient->getService(SERVICE_UUID);
  if (!pService) { Serial.println("Service not found"); pClient->disconnect(); return false; }

  pWriteChar = pService->getCharacteristic(CHAR_WRITE_UUID);
  pNotifyChar = pService->getCharacteristic(CHAR_NOTIFY_UUID);

  if (!pWriteChar || !pNotifyChar) {
    Serial.println("Characteristics not found");
    pClient->disconnect();
    return false;
  }

  if (pNotifyChar->canNotify()) {
    pNotifyChar->subscribe(false,notifyCallback);
  }

  connected = true;
  return true;
}
void sendFakeRequest() {
	if (WiFi.status() != WL_CONNECTED) {
		Serial.println("WiFi no conectado");
		return;
	}

	HTTPClient http;
	http.begin("http://10.251.42.69:8000/api/log_bms");
	http.addHeader("Content-Type", "application/json");
  	int httpCode = http.POST("{\"test\":\"data\"}");
	if (httpCode > 0) {
	  		Serial.printf("Fake request sent: %d\n", httpCode);
	} else {
	  		Serial.println("Error sending fake POST");
	}
	http.end();
}

void setup() {
  Serial.begin(115200);
  while (!Serial);
  connectWiFi();
  sendFakeRequest();
  NimBLEDevice::init("");
  connectToBMS();
  Serial.println("SD initialized successfully!");
}

void loop() { 
  if (millis() - lastNotifyTime > 5000) {
      Serial.println("No data received for 5 seconds, restarting...");
      ESP.restart();
    }

  if (pWriteChar) {
    pWriteChar->writeValue((uint8_t*)CMD_BASIC, sizeof(CMD_BASIC));
    delay(250);
    pWriteChar->writeValue((uint8_t*)CMD_CELLS, sizeof(CMD_CELLS));
    delay(250);
    pWriteChar->writeValue((uint8_t*)CMD_HW, sizeof(CMD_HW));
    delay(500);
  }
}
