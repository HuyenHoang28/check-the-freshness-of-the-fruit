/*
 * ESP32-CAM làm tất cả: camera + LCD1602 I2C + DHT22 + HX711 (+ MQ qua ADS1115 nếu có)
 *
 * - Camera: http://<ip>/capture  (iot_server.py lấy ảnh bằng --cam http://<ip>)
 * - Cảm biến: mỗi 3 s gửi JSON tới SERVER_URL, hiện kết quả server trả về lên LCD
 * - Không nối được server: LCD hiện số liệu cảm biến (chế độ offline)
 *
 * Arduino IDE: Board = "AI Thinker ESP32-CAM", PSRAM = Enabled.
 * Thư viện: DHT sensor library (Adafruit), HX711 (Bogdan Necula),
 *           LiquidCrystal I2C (Frank de Brabander), ArduinoJson,
 *           Adafruit ADS1X15 (chỉ khi USE_ADS1115 = 1)
 *
 * SƠ ĐỒ CHÂN (ESP32-CAM tháo khỏi đế MB, cắm breadboard, nguồn 5V ngoài):
 *   5V    -> nguồn 5V (+), LCD VCC, (MQ VCC, ADS1115 VDD)
 *   GND   -> GND chung
 *   3V3   -> DHT22 +, HX711 VCC
 *   IO15  -> SDA của LCD (và ADS1115)
 *   IO14  -> SCL của LCD (và ADS1115)
 *   IO13  -> DHT22 DATA
 *   IO2   -> HX711 DT
 *   IO12  -> HX711 SCK
 *   IO4   -> đèn flash có sẵn trên board
 *   ADS1115: A0 <- MQ-135 AO, A1 <- MQ-3 AO, ADDR -> GND
 *
 * LƯU Ý: nạp code khi ESP32-CAM cắm trên đế MB (không cắm breadboard).
 */
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>
#include <HX711.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include "esp_camera.h"

// ====== SỬA CHO ĐÚNG ======
#define USE_ADS1115 0  // 1 nếu đã mua module ADS1115 để đọc 2 cảm biến MQ
const char *WIFI_SSID = "TEN_WIFI";  // WiFi 2.4 GHz, cùng mạng với laptop
const char *WIFI_PASS = "MAT_KHAU_WIFI";
const char *SERVER_URL = "http://192.168.1.10:8000/api/sensor";  // IP laptop
const uint8_t LCD_ADDR = 0x27;  // không hiện chữ thì thử 0x3F
float calibrationFactor = 420.0;  // hiệu chuẩn bằng lệnh k<gram> (cần đế MB + Serial Monitor)
// ===========================

#if USE_ADS1115
#include <Adafruit_ADS1X15.h>
Adafruit_ADS1115 ads;
#endif

// Chân cảm biến
#define I2C_SDA 15
#define I2C_SCL 14
#define DHT_PIN 13
#define HX711_DOUT 2
#define HX711_SCK 12
#define FLASH_LED_PIN 4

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

const unsigned long SEND_INTERVAL_MS = 3000;
const unsigned long MQ_WARMUP_MS = 60000;

WebServer server(80);
LiquidCrystal_I2C lcd(LCD_ADDR, 16, 2);
DHT dht(DHT_PIN, DHT22);
HX711 scale;
Preferences prefs;
unsigned long lastSend = 0;
bool serverOk = false;

struct Reading {
  float temp, hum, weight;
  int mq135, mq3;  // -1 = không có cảm biến
};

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
  server.send(200, "text/html", "<h3>ESP32-CAM OK</h3><img src='/capture' width=480>");
}

// ---------------- Cảm biến ----------------
int readMq(int channel) {
#if USE_ADS1115
  // MQ cấp 5V, ADS1115 đọc thẳng 0-5V. Quy đổi về thang 0-4095 giống ESP32 + cầu chia áp
  // để dùng chung ngưỡng với iot_server.py.
  float volts = ads.computeVolts(ads.readADC_SingleEnded(channel));
  return constrain((int)(volts * 2.0 / 3.0 / 3.3 * 4095), 0, 4095);
#else
  return -1;
#endif
}

Reading readSensors() {
  Reading r;
  r.temp = dht.readTemperature();
  r.hum = dht.readHumidity();
  r.weight = scale.wait_ready_timeout(500) ? scale.get_units(5) : NAN;
  if (!isnan(r.weight) && fabs(r.weight) < 2) r.weight = 0;
  r.mq135 = readMq(0);
  r.mq3 = readMq(1);
  return r;
}

void lcdPrint(const String &l1, const String &l2) {
  lcd.setCursor(0, 0); lcd.print(l1.substring(0, 16)); for (int i = l1.length(); i < 16; i++) lcd.print(' ');
  lcd.setCursor(0, 1); lcd.print(l2.substring(0, 16)); for (int i = l2.length(); i < 16; i++) lcd.print(' ');
}

void showLocal(const Reading &r) {
  char l1[17], l2[17];
  if (r.mq135 >= 0) snprintf(l1, sizeof(l1), "G:%d A:%d", r.mq135, r.mq3);
  else if (WiFi.status() == WL_CONNECTED) snprintf(l1, sizeof(l1), "%s", WiFi.localIP().toString().c_str());
  else snprintf(l1, sizeof(l1), "Offline");
  snprintf(l2, sizeof(l2), "%.0fC %.0f%% %.0fg", r.temp, r.hum, r.weight);
  lcdPrint(l1, l2);
}

void sendToServer(const Reading &r) {
  if (WiFi.status() != WL_CONNECTED) { serverOk = false; return; }
  JsonDocument doc;
  if (!isnan(r.temp)) doc["temp"] = r.temp; else doc["temp"] = nullptr;
  if (!isnan(r.hum)) doc["hum"] = r.hum; else doc["hum"] = nullptr;
  if (!isnan(r.weight)) doc["weight"] = r.weight; else doc["weight"] = nullptr;
  if (r.mq135 >= 0) { doc["mq135"] = r.mq135; doc["mq3"] = r.mq3; }
  else { doc["mq135"] = nullptr; doc["mq3"] = nullptr; }
  doc["warming_up"] = r.mq135 >= 0 && millis() < MQ_WARMUP_MS;
  String body;
  serializeJson(doc, body);

  HTTPClient http;
  http.setTimeout(3000);
  http.begin(SERVER_URL);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(body);
  if (code == 200) {
    JsonDocument res;
    if (!deserializeJson(res, http.getString())) {
      lcdPrint(res["line1"] | "", res["line2"] | "");
      serverOk = true;
    }
  } else {
    serverOk = false;
  }
  http.end();
}

void handleSerial() {
  if (!Serial.available()) return;
  String cmd = Serial.readStringUntil('\n');
  cmd.trim();
  if (cmd == "t") { scale.tare(20); Serial.println("Da tare can."); }
  else if (cmd.startsWith("k")) {
    float grams = cmd.substring(1).toFloat();
    if (grams <= 0) { Serial.println("Vi du: k500"); return; }
    calibrationFactor = scale.get_value(20) / grams;
    scale.set_scale(calibrationFactor);
    prefs.putFloat("cal", calibrationFactor);
    Serial.printf("He so hieu chuan moi = %.3f (da luu)\n", calibrationFactor);
  } else if (cmd == "s") {
    Reading r = readSensors();
    Serial.printf("T=%.1f H=%.1f W=%.1fg MQ135=%d MQ3=%d\n", r.temp, r.hum, r.weight, r.mq135, r.mq3);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(FLASH_LED_PIN, OUTPUT);
  digitalWrite(FLASH_LED_PIN, LOW);

  Wire.begin(I2C_SDA, I2C_SCL);
  lcd.init();
  lcd.backlight();
  lcdPrint("Fruit Freshness", "Khoi dong cam...");

  if (!initCamera()) {
    lcdPrint("Loi camera!", "Kiem tra cap dep");
    Serial.println("Loi khoi tao camera!");
    delay(3000);
    ESP.restart();
  }

  dht.begin();
#if USE_ADS1115
  if (!ads.begin(0x48, &Wire)) lcdPrint("Khong thay", "ADS1115");
  ads.setGain(GAIN_TWOTHIRDS);  // đo tới 6.144 V
#endif

  prefs.begin("fruit", false);
  calibrationFactor = prefs.getFloat("cal", calibrationFactor);
  scale.begin(HX711_DOUT, HX711_SCK);
  scale.set_scale(calibrationFactor);
  lcdPrint("Dang tare can...", "De trong ban can");
  delay(1500);
  if (scale.wait_ready_timeout(1000)) scale.tare(20);

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  lcdPrint("Ket noi WiFi...", WIFI_SSID);
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) delay(300);
  if (WiFi.status() == WL_CONNECTED) {
    // Ghi lại IP này để chạy: python iot_server.py --cam http://<IP>
    lcdPrint("Camera IP:", WiFi.localIP().toString());
    Serial.print("Camera: http://"); Serial.print(WiFi.localIP()); Serial.println("/capture");
    delay(5000);
  } else {
    lcdPrint("WiFi loi", "Kiem tra ten/MK");
    delay(3000);
  }

  server.on("/", handleRoot);
  server.on("/capture", handleCapture);
  server.begin();
}

void loop() {
  server.handleClient();
  handleSerial();
  if (millis() - lastSend < SEND_INTERVAL_MS) return;
  lastSend = millis();

  Reading r = readSensors();
  Serial.printf("T=%.1f H=%.1f W=%.1fg MQ135=%d MQ3=%d\n", r.temp, r.hum, r.weight, r.mq135, r.mq3);
  sendToServer(r);
  if (!serverOk) showLocal(r);
  if (WiFi.status() != WL_CONNECTED) WiFi.reconnect();
}
