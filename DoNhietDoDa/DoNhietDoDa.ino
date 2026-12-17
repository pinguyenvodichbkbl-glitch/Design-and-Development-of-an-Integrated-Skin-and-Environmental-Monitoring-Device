/*
  Đo nhiệt độ bề mặt và vi khí hậu bằng ESP32 DevKit V1 (WROOM-32).
  I2C: SDA = GPIO21, SCL = GPIO22. Nút đo: GPIO4 nối xuống GND khi nhấn.
  MLX90614 = 0x5A, SHT20/21/25 = 0x40, SSD1306 128x64 = 0x3C.
  Mỗi lần nhấn: lấy 10 mẫu nhiệt độ vật thể, đọc nhiệt độ và độ ẩm không khí.
  Màn hình dùng chữ không dấu cho font System5x7. Serial Monitor: 115200 baud.
  Hai thư viện trong src là SSD1306Ascii 1.3.5 và SHT2x 0.5.6.
*/

#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include "wifi_config.h"
#include "src/SSD1306AsciiWire.h"
#include "src/SHT2x/SHT2x.h"

constexpr unsigned long WIFI_RETRY_MS = 30000;
constexpr uint16_t HTTP_TIMEOUT_MS = 3000;
bool wifiWasConnected = false;
unsigned long lastWifiAttempt = 0;

constexpr int PIN_SDA = 21;
constexpr int PIN_SCL = 22;
constexpr int PIN_BUTTON = 4;
constexpr uint8_t OLED_ADDR = 0x3C;
constexpr uint8_t MLX_ADDR = 0x5A;
constexpr uint8_t MLX_OBJECT_REGISTER = 0x07;
constexpr unsigned int SAMPLE_COUNT = 10;
constexpr unsigned long SAMPLE_INTERVAL_MS = 50;
constexpr unsigned long RESULT_HOLD_MS = 3000;
constexpr unsigned long DEBOUNCE_MS = 35;
constexpr float ALERT_C = 38.0f;

SSD1306AsciiWire oled;
SHT2x climate(&Wire);
bool busReady = false;
bool oledReady = false;
bool climateReady = false;
bool showingResult = false;
unsigned long resultSince = 0;

int rawButton = HIGH;
int stableButton = HIGH;
unsigned long buttonChangedAt = 0;

bool responds(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

void statusPage(const char* title, const char* detail, const char* hint) {
  Serial.printf("%s | %s | %s\n", title, detail, hint);
  if (!oledReady) return;
  oled.set1X();
  oled.clear();
  oled.setCursor(0, 0);
  oled.print(title);
  oled.setCursor(0, 3);
  oled.print(detail);
  oled.setCursor(0, 6);
  oled.print(hint);
}

void readyPage() {
  statusPage("SAN SANG", "Nhan nut de do", "MLX90614 + SHT2x");
}

void startWiFi() {
  if (WIFI_SSID[0] == '\0') {
    Serial.println("Chua cau hinh WiFi trong wifi_config.h. Do offline.");
    return;
  }

  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  lastWifiAttempt = millis();
  Serial.println("Dang ket noi WiFi...");
}

void serviceWiFi() {
  if (WIFI_SSID[0] == '\0') return;

  const bool connected = WiFi.status() == WL_CONNECTED;
  if (connected != wifiWasConnected) {
    wifiWasConnected = connected;
    if (connected) {
      Serial.printf("WiFi da ket noi | IP ESP32: %s\n", WiFi.localIP().toString().c_str());
    } else {
      Serial.println("Mat ket noi WiFi. Van co the do.");
      lastWifiAttempt = millis();
    }
  }
  if (!connected && millis() - lastWifiAttempt >= WIFI_RETRY_MS) {
    lastWifiAttempt = millis();
    WiFi.reconnect();
  }
}

void sendToBackend(float surfaceC, float airC, float humidity) {
  if (SERVER_URL[0] == '\0') {
    Serial.println("Chua cau hinh SERVER_URL trong wifi_config.h.");
    return;
  }
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Chua gui API: WiFi chua ket noi.");
    return;
  }

  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);
  if (!http.begin(client, SERVER_URL)) {
    Serial.println("Khong khoi tao duoc HTTP. Kiem tra SERVER_URL.");
    return;
  }

  http.addHeader("Content-Type", "application/json");
  char payload[112];
  snprintf(payload, sizeof(payload),
           "{\"surface_temp\":%.2f,\"air_temp\":%.1f,\"humidity\":%.1f}",
           surfaceC, airC, humidity);
  const int code = http.POST(String(payload));
  if (code >= 200 && code < 300) {
    Serial.printf("Da gui API | HTTP %d\n", code);
  } else if (code > 0) {
    Serial.printf("API tra ve loi | HTTP %d\n", code);
  } else {
    Serial.printf("Loi ket noi API | %s\n", HTTPClient::errorToString(code).c_str());
  }
  http.end();
}

// Kiểm tra lại khi nhấn nút để có thể sửa dây rồi đo lại.
bool prepareHardware() {
  if (!busReady) {
    busReady = Wire.begin(PIN_SDA, PIN_SCL, 100000);
    if (!busReady) {
      Serial.println("Loi khoi tao I2C GPIO21/22");
      return false;
    }
    Wire.setTimeOut(100);
  }
  if (!responds(OLED_ADDR)) {
    oledReady = false;
    Serial.println("Loi OLED 0x3C: kiem tra nguon, SDA, SCL roi nhan nut.");
    return false;
  }
  if (!oledReady) {
    oled.begin(&Adafruit128x64, OLED_ADDR);
    oled.setFont(System5x7);
    oledReady = true;
  }
  if (!responds(MLX_ADDR)) {
    statusPage("LOI MLX90614", "Khong thay 0x5A", "Kiem tra day, nhan do");
    return false;
  }
  if (!climateReady) {
    climateReady = climate.begin();
  } else {
    climateReady = climate.isConnected();
  }
  if (!climateReady) {
    statusPage("LOI SHT2x", "Kiem tra SHT o 0x40", "Nhan nut de thu lai");
    return false;
  }
  return true;
}

// SMBus PEC: CRC-8, đa thức 0x07, giá trị đầu 0.
uint8_t mlxPec(const uint8_t* bytes, size_t length) {
  uint8_t crc = 0;
  for (size_t i = 0; i < length; ++i) {
    crc ^= bytes[i];
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x80) ? ((crc << 1) ^ 0x07) : (crc << 1);
    }
  }
  return crc;
}

bool readSurfaceCentiC(int32_t& value) {
  Wire.beginTransmission(MLX_ADDR);
  Wire.write(MLX_OBJECT_REGISTER);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(MLX_ADDR, size_t(3)) != 3) return false;

  const uint8_t lowByteValue = Wire.read();
  const uint8_t highByteValue = Wire.read();
  const uint8_t receivedPec = Wire.read();
  const uint8_t frame[] = {
    uint8_t(MLX_ADDR << 1), MLX_OBJECT_REGISTER, uint8_t((MLX_ADDR << 1) | 1),
    lowByteValue, highByteValue
  };
  if ((highByteValue & 0x80) || mlxPec(frame, sizeof(frame)) != receivedPec) return false;

  // 1 đơn vị = 0,02 kelvin. Tính theo phần trăm độ C trước khi lấy trung bình.
  const uint16_t raw = (uint16_t(highByteValue) << 8) | lowByteValue;
  value = int32_t(raw) * 2 - 27315;
  return true;
}

void showMeasurement(float surfaceC, float airC, float humidity) {
  oled.set1X();
  oled.clear();
  oled.setCursor(0, 0);
  oled.print("NHIET DO BE MAT");
  oled.setCursor(0, 1);
  oled.set2X();
  oled.print(surfaceC, 2);
  oled.print(" C");
  oled.set1X();
  oled.setCursor(0, 4);
  oled.print("Khong khi: ");
  oled.print(airC, 1);
  oled.print(" C");
  oled.setCursor(0, 5);
  oled.print("Do am KK: ");
  oled.print(humidity, 1);
  oled.print(" %");
  oled.setCursor(0, 7);
  oled.print(surfaceC > ALERT_C ? "CANH BAO: NHIET CAO" : "Da do xong");
  Serial.printf("Be mat: %.2f C | Khong khi: %.1f C | Do am: %.1f %%RH%s\n",
                surfaceC, airC, humidity, surfaceC > ALERT_C ? " | NHIET CAO" : "");
}

void measureOnce() {
  showingResult = false;
  if (!prepareHardware()) return;
  statusPage("DANG DO...", "Giu yen dau do", "");
  int32_t totalCentiC = 0;
  for (unsigned int i = 0; i < SAMPLE_COUNT; ++i) {
    int32_t sample;
    if (!readSurfaceCentiC(sample)) {
      statusPage("LOI DOC MLX90614", "Mau nhiet do bi loi", "Nhan nut de thu lai");
      return;
    }
    totalCentiC += sample;
    if (i + 1 < SAMPLE_COUNT) delay(SAMPLE_INTERVAL_MS);
  }
  if (!climate.read()) {
    climateReady = false;
    statusPage("LOI DOC SHT2x", "Kiem tra cam bien", "Nhan nut de thu lai");
    return;
  }
  const float surfaceC = totalCentiC / (100.0f * SAMPLE_COUNT);
  const float airC = climate.getTemperature();
  const float humidity = climate.getHumidity();
  showMeasurement(surfaceC, airC, humidity);
  sendToBackend(surfaceC, airC, humidity);
  resultSince = millis();
  showingResult = true;
}

bool buttonPressed() {
  const unsigned long now = millis();
  const int level = digitalRead(PIN_BUTTON);
  if (level != rawButton) {
    rawButton = level;
    buttonChangedAt = now;
  }
  if (level == stableButton || now - buttonChangedAt < DEBOUNCE_MS) return false;
  stableButton = level;
  return stableButton == LOW;
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  delay(300);  // Chờ các module ổn định sau khi cấp nguồn.
  rawButton = stableButton = digitalRead(PIN_BUTTON);
  buttonChangedAt = millis();
  if (prepareHardware()) readyPage();
  startWiFi();
}

void loop() {
  serviceWiFi();
  if (buttonPressed()) measureOnce();
  if (showingResult && millis() - resultSince >= RESULT_HOLD_MS) {
    showingResult = false;
    readyPage();
  }
  delay(4);
}