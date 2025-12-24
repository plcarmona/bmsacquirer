// main.ino - JBD BMS Direct Connect (Fixed for ESP32 Arduino Core 3.x)

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEClient.h>

// JBD UUIDs
static BLEUUID serviceUUID("0000ff00-0000-1000-8000-00805f9b34fb");
static BLEUUID charWriteUUID("0000ff02-0000-1000-8000-00805f9b34fb");
static BLEUUID charNotifyUUID("0000ff01-0000-1000-8000-00805f9b34fb");

// Commands (const is fine)
static const uint8_t CMD_BASIC[] = {0xDD, 0xA5, 0x03, 0x00, 0xFF, 0xFD, 0x77};
static const uint8_t CMD_CELLS[] = {0xDD, 0xA5, 0x04, 0x00, 0xFF, 0xFC, 0x77};
static const uint8_t CMD_HW[]    = {0xDD, 0xA5, 0x05, 0x00, 0xFF, 0xFB, 0x77};

// Your BMS MAC: a5:c2:37:56:e9:36
static uint8_t JBD_BMS_ADDR[6] = {0xA5, 0xC2, 0x37, 0x56, 0xE9, 0x36};

static BLERemoteCharacteristic* pWriteChar = nullptr;
static BLERemoteCharacteristic* pNotifyChar = nullptr;
static BLEClient* pClient = nullptr;
static bool connected = false;
static std::string notifyData;

static void notifyCallback(BLERemoteCharacteristic* pChar,
                           uint8_t* pData, size_t length, bool isNotify) {
  notifyData.append((char*)pData, length);

  if (!notifyData.empty() && notifyData.back() == 0x77) {  // Packet complete
    uint8_t cmd = (uint8_t)notifyData[1];
    if (cmd == 0x03) parseBasic(notifyData);
    else if (cmd == 0x04) parseCells(notifyData);
    else if (cmd == 0x05) parseHw(notifyData);
    notifyData.clear();
  }
}

void parseBasic(const std::string& data) {
  if (data.length() < 33 || (uint8_t)data[0] != 0xDD || (uint8_t)data[1] != 0x03) {
    return;
  }

  uint16_t voltage = ((uint8_t)data[4] << 8) | (uint8_t)data[5];
  int16_t current  = ((uint8_t)data[6] << 8) | (uint8_t)data[7];
  uint16_t remain  = ((uint8_t)data[8] << 8) | (uint8_t)data[9];
  uint8_t rsoc     = (uint8_t)data[23];
  uint8_t ntc_cnt  = (uint8_t)data[26];

  Serial.println("=== Basic Info ===");
  Serial.printf("Pack Voltage:     %.2f V\n", voltage / 100.0f);
  Serial.printf("Current:          %.2f A %s\n", abs(current / 100.0f),
                current >= 0 ? "(charging)" : "(discharging)");
  Serial.printf("Remaining Cap.:   %.2f Ah\n", remain / 100.0f);
  Serial.printf("SoC:              %d%%\n", rsoc);

  for (uint8_t i = 0; i < ntc_cnt && i < 4; i++) {
    uint16_t raw = ((uint8_t)data[27 + 2*i] << 8) | (uint8_t)data[27 + 2*i + 1];
    Serial.printf("Temp %d:           %.1f °C\n", i + 1, (raw - 2731) / 10.0f);
  }
  Serial.println();
}
void parseCells(const std::string& data) {
  if (data.length() < 10 || (uint8_t)data[0] != 0xDD || (uint8_t)data[1] != 0x04) {
    Serial.println("Invalid cell voltage packet");
    return;
  }

  uint8_t payload_len = (uint8_t)data[3];
  uint8_t cell_count = payload_len / 2;  // Each cell = 2 bytes

  if (payload_len % 2 != 0 || payload_len > 32) {  // Sanity check (max ~16 cells)
    Serial.println("Invalid payload length for cells");
    return;
  }

  Serial.printf("Cell Voltages (%d cells): ", cell_count);
  for (uint8_t i = 0; i < cell_count; i++) {
    uint16_t mv = ((uint8_t)data[4 + 2*i] << 8) | (uint8_t)data[4 + 2*i + 1];
    Serial.printf("%.3fV ", mv / 1000.0f);
  }
  Serial.println("\n==================");
}

void parseHw(const std::string& data) {
  if (data.length() < 20) return;
  Serial.println("=== Hardware Info ===");
  // Note: The actual format for command 0x05 is usually just a string (device name)
  // Your version tried to parse version/date — but most JBD BMS return a simple string.
  std::string name = data.substr(4, data[3]);
  Serial.printf("Device Name: %s\n", name.c_str());
  Serial.println("=====================");
}

bool connectToBMS() {
  Serial.print("Connecting to JBD BMS ");
  for (int i = 0; i < 6; i++) {
    if (i > 0) Serial.print(":");
    Serial.printf("%02X", JBD_BMS_ADDR[i]);
  }
  Serial.println("...");

  pClient = BLEDevice::createClient();

  BLEAddress address(JBD_BMS_ADDR);  // Correct constructor (non-const array)
  if (!pClient->connect(address)) {
    Serial.println("Connection failed!");
    return false;
  }

  Serial.println("Connected!");

  BLERemoteService* pService = pClient->getService(serviceUUID);
  if (!pService) {
    Serial.println("Service not found");
    pClient->disconnect();
    return false;
  }

  pWriteChar = pService->getCharacteristic(charWriteUUID);
  pNotifyChar = pService->getCharacteristic(charNotifyUUID);

  if (!pWriteChar || !pNotifyChar) {
    Serial.println("Characteristics not found");
    pClient->disconnect();
    return false;
  }

  if (pNotifyChar->canNotify()) {
    pNotifyChar->registerForNotify(notifyCallback);
  }

  connected = true;
  return true;
}

void setup() {
  Serial.begin(115200);
  while (!Serial);

  Serial.println("\nJBD BMS Reader starting...");
  BLEDevice::init("");

  if (!connectToBMS()) {
    Serial.println("Initial connection failed. Will retry in loop.");
  }
}

void loop() {
  if (!connected) {
    delay(5000);
    connectToBMS();
    return;
  }

  if (pWriteChar) {
    // Fix: explicit cast to uint8_t*
    pWriteChar->writeValue((uint8_t*)CMD_BASIC, sizeof(CMD_BASIC));
    delay(1000);

    pWriteChar->writeValue((uint8_t*)CMD_CELLS, sizeof(CMD_CELLS));
    delay(1000);

    pWriteChar->writeValue((uint8_t*)CMD_HW, sizeof(CMD_HW));
    delay(5000);
  }
}
