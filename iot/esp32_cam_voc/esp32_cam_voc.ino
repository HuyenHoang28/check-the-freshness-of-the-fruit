/*
 * ESP32-CAM + MQ-135 (VOC) + LCD1602 I2C + OLED SSD1306 128x64 I2C
 *
 * - Camera: http://<ip>/capture  -> chạy: python iot_server.py --cam http://<ip>
 * - MQ-135: chân trống của ESP32-CAM chỉ có ADC2, mà ADC2 không đọc được khi
 *   WiFi đang bật. Vì vậy cứ MQ_READ_INTERVAL_MS, board tắt WiFi ~1-3 s,
 *   đọc MQ-135, rồi bật WiFi lại. Khí thay đổi chậm nên không ảnh hưởng kết quả.
 * - Gửi số liệu khí lên server, hiện kết quả server trả về lên LCD.
 *
 * Arduino IDE: Board = "AI Thinker ESP32-CAM", PSRAM = Enabled.
 * Thư viện: LiquidCrystal I2C (Frank de Brabander), ArduinoJson,
 *   Adafruit SSD1306, Adafruit GFX.
 *
 * SƠ ĐỒ CHÂN (ESP32-CAM tháo khỏi đế MB, cắm breadboard, nguồn 5V ngoài):
 *   5V   -> thanh 5V: nguồn 5V, LCD VCC, MQ-135 VCC
 *   GND  -> thanh GND chung
 *   IO15 -> LCD SDA
 *   IO14 -> LCD SCL
 *   OLED SSD1306 (4 chân): VCC -> 3.3V hoặc 5V, GND, SDA -> IO15, SCL -> IO14
 *   (OLED và LCD dùng chung 2 chân I2C, địa chỉ khác nhau: OLED 0x3C, LCD 0x27)
 *   IO13 <- MQ-135 AO QUA CẦU CHIA ÁP (AO -10k- IO13 -20k- GND). KHÔNG nối thẳng!
 *   (MQ-135 DO để trống)
 *
 * Nạp code khi ESP32-CAM cắm trên đế MB.
 */
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <ArduinoJson.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "esp_camera.h"

// ====== SỬA CHO ĐÚNG ======
const char *WIFI_SSID = "TEN_WIFI";  // WiFi 2.4 GHz, cùng mạng với laptop
const char *WIFI_PASS = "MAT_KHAU_WIFI";
const char *SERVER_URL = "http://192.168.1.10:8000/api/sensor";  // IP laptop
const uint8_t LCD_ADDR = 0x27;  // không hiện chữ thì thử 0x3F
const uint8_t OLED_ADDR = 0x3C; // không sáng thì thử 0x3D
// ===========================

#define I2C_SDA 15
#define I2C_SCL 14
#define MQ135_PIN 13
#define FLASH_LED_PIN 4

const unsigned long MQ_READ_INTERVAL_MS = 30000;  // đọc khí mỗi 30 s
const unsigned long SEND_INTERVAL_MS = 5000;      // gửi server mỗi 5 s
const unsigned long MQ_WARMUP_MS = 120000;        // làm nóng MQ 2 phút

// Chân camera AI-Thinker
#define PWDN_GPIO_NUM 32
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM 0
#define SIOD_GPIO_NUM 26
#define SIOC_GPIO_NUM 27
#define Y9_GPIO_NUM 35
#define Y8_GPIO_NUM 34
#define Y7_GPIO_NUM 39
#define Y6_GPIO_NUM 36
#define Y5_GPIO_NUM 21
#define Y4_GPIO_NUM 19
#define Y3_GPIO_NUM 18
#define Y2_GPIO_NUM 5
#define VSYNC_GPIO_NUM 25
#define HREF_GPIO_NUM 23
#define PCLK_GPIO_NUM 22

WebServer server(80);
LiquidCrystal_I2C lcd(LCD_ADDR, 16, 2);
Adafruit_SSD1306 oled(128, 64, &Wire, -1);
bool oledOk = false;
int mq135 = -1;
unsigned long lastMqRead = 0, lastSend = 0;
bool serverOk = false;

void lcdPrint(const String &l1, const String &l2) {
  lcd.setCursor(0, 0); lcd.print(l1.substring(0, 16)); for (int i = l1.length(); i < 16; i++) lcd.print(' ');
  lcd.setCursor(0, 1); lcd.print(l2.substring(0, 16)); for (int i = l2.length(); i < 16; i++) lcd.print(' ');
}

// OLED: chữ to TUOI / SAP HONG / HONG (không dấu)
void oledShow(const String &status, float score, bool hasScore, const String &sub) {
  if (!oledOk) return;
  String big;
  if (status == "FRESH") big = "TUOI";
  else if (status == "WARNING") big = "SAP HONG";
  else if (status == "SPOILED") big = "HONG";
  else if (status == "NO_FRUIT") big = "NO QUA";
  else big = "...";
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);
  oled.setCursor(0, 0);
  oled.print(sub.substring(0, 21));
  oled.setTextSize(big.length() <= 5 ? 3 : 2);
  int w = big.length() * (big.length() <= 5 ? 18 : 12);
  oled.setCursor((128 - w) / 2, 22);
  oled.print(big);
  oled.setTextSize(1);
  oled.setCursor(0, 56);
  if (hasScore) oled.printf("Diem hong: %.0f%%", score * 100);
  else oled.print("Chua du du lieu");
  oled.display();
}

void oledMsg(const String &l1, const String &l2) {
  if (!oledOk) return;
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);
  oled.setCursor(0, 20); oled.print(l1);
  oled.setCursor(0, 36); oled.print(l2);
  oled.display();
}

// ---------------- Camera ----------------
bool initCamera() {
  camera_config_t c = {};
  c.ledc_channel = LEDC_CHANNEL_0;
  c.ledc_timer = LEDC_TIMER_0;
  c.pin_d0 = Y2_GPIO_NUM;  c.pin_d1 = Y3_GPIO_NUM;
  c.pin_d2 = Y4_GPIO_NUM;  c.pin_d3 = Y5_GPIO_NUM;
  c.pin_d4 = Y6_GPIO_NUM;  c.pin_d5 = Y7_GPIO_NUM;
  c.pin_d6 = Y8_GPIO_NUM;  c.pin_d7 = Y9_GPIO_NUM;
  c.pin_xclk = XCLK_GPIO_NUM;
  c.pin_pclk = PCLK_GPIO_NUM;
  c.pin_vsync = VSYNC_GPIO_NUM;
  c.pin_href = HREF_GPIO_NUM;
  c.pin_sccb_sda = SIOD_GPIO_NUM;
  c.pin_sccb_scl = SIOC_GPIO_NUM;
  c.pin_pwdn = PWDN_GPIO_NUM;
  c.pin_reset = RESET_GPIO_NUM;
  c.xclk_freq_hz = 20000000;
  c.pixel_format = PIXFORMAT_JPEG;
  c.frame_size = FRAMESIZE_VGA;
  c.jpeg_quality = 12;
  c.fb_count = psramFound() ? 2 : 1;
  c.fb_location = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  c.grab_mode = CAMERA_GRAB_LATEST;
  return esp_camera_init(&c) == ESP_OK;
}

void handleCapture() {
  bool flash = server.hasArg("flash") && server.arg("flash") == "1";
  if (flash) { digitalWrite(FLASH_LED_PIN, HIGH); delay(150); }
  camera_fb_t *fb = esp_camera_fb_get();
  if (fb) { esp_camera_fb_return(fb); fb = esp_camera_fb_get(); }
  if (flash) digitalWrite(FLASH_LED_PIN, LOW);
  if (!fb) { server.send(500, "text/plain", "Camera capture failed"); return; }
  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(fb->len);
  server.send(200, "image/jpeg", "");
  server.client().write(fb->buf, fb->len);
  esp_camera_fb_return(fb);
}

void handleRoot() {
  char html[200];
  snprintf(html, sizeof(html), "<h3>ESP32-CAM OK</h3><p>MQ-135 = %d</p><img src='/capture' width=480>", mq135);
  server.send(200, "text/html", html);
}

// ---------------- WiFi ----------------
bool connectWifi(unsigned long timeoutMs) {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) delay(200);
  return WiFi.status() == WL_CONNECTED;
}

// Tắt WiFi, đọc ADC2, bật WiFi lại
void readMqWithWifiOff() {
  server.close();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  delay(100);

  long sum = 0;
  for (int i = 0; i < 20; i++) { sum += analogRead(MQ135_PIN); delay(5); }
  mq135 = sum / 20;
  Serial.printf("MQ135 = %d\n", mq135);

  connectWifi(10000);
  server.begin();
}

// ---------------- Server ----------------
void sendToServer() {
  if (WiFi.status() != WL_CONNECTED) { serverOk = false; return; }
  JsonDocument doc;
  doc["temp"] = nullptr;
  doc["hum"] = nullptr;
  doc["weight"] = nullptr;
  if (mq135 >= 0) doc["mq135"] = mq135; else doc["mq135"] = nullptr;
  doc["mq3"] = nullptr;
  doc["warming_up"] = millis() < MQ_WARMUP_MS;
  String body;
  serializeJson(doc, body);

  HTTPClient http;
  http.setTimeout(2000);
  http.setConnectTimeout(1500);
  http.begin(SERVER_URL);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(body);
  Serial.printf("POST %s -> %d (%s)\n", SERVER_URL, code, code > 0 ? "ok" : http.errorToString(code).c_str());
  if (code == 200) {
    JsonDocument res;
    if (!deserializeJson(res, http.getString())) {
      String l2 = millis() < MQ_WARMUP_MS ? String("Lam nong MQ...") : String("VOC: ") + mq135;
      lcdPrint(res["line1"] | "", l2);
      oledShow(res["status"] | "UNKNOWN", res["score"] | 0.0f, !res["score"].isNull(), res["line1"] | "");
      serverOk = true;
    }
  } else {
    serverOk = false;
  }
  http.end();
}

void setup() {
  Serial.begin(115200);
  pinMode(FLASH_LED_PIN, OUTPUT);
  digitalWrite(FLASH_LED_PIN, LOW);
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  Wire.begin(I2C_SDA, I2C_SCL);
  lcd.init();
  lcd.backlight();
  lcdPrint("Fruit Freshness", "Khoi dong cam...");
  oledOk = oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (!oledOk) Serial.println("Khong thay OLED (kiem tra day/dia chi 0x3C)");
  oledMsg("Fruit Freshness", "Khoi dong...");

  if (!initCamera()) {
    lcdPrint("Loi camera!", "Kiem tra cap dep");
    Serial.println("Loi khoi tao camera!");
    delay(3000);
    ESP.restart();
  }

  lcdPrint("Ket noi WiFi...", WIFI_SSID);
  if (connectWifi(20000)) {
    // Ghi lại IP này để chạy: python iot_server.py --cam http://<IP>
    lcdPrint("Camera IP:", WiFi.localIP().toString());
    Serial.print("Camera: http://"); Serial.print(WiFi.localIP()); Serial.println("/capture");
  } else {
    lcdPrint("WiFi loi", "Kiem tra ten/MK");
  }
  server.on("/", handleRoot);
  server.on("/capture", handleCapture);
  server.begin();
  delay(5000);
  lastMqRead = millis() - MQ_READ_INTERVAL_MS;  // đọc khí ngay lần đầu
}

void loop() {
  server.handleClient();

  if (millis() - lastMqRead >= MQ_READ_INTERVAL_MS) {
    lastMqRead = millis();
    readMqWithWifiOff();
  }

  if (millis() - lastSend >= SEND_INTERVAL_MS) {
    lastSend = millis();
    sendToServer();
    if (!serverOk) {
      String l1 = WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String("WiFi loi");
      String l2 = millis() < MQ_WARMUP_MS ? String("Lam nong MQ...") : String("VOC: ") + mq135;
      lcdPrint(l1, l2);
      oledMsg("Mat ket noi server", l2);
    }
  }

  if (WiFi.status() != WL_CONNECTED) connectWifi(5000);
}
