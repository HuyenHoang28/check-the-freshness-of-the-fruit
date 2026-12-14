/*
 * ESP32 DevKit (board cảm biến): DHT22 + cân HX711 + MQ-135 + MQ-3 + LCD1602 I2C + OLED SSD1306
 *
 * Gửi JSON {temp, hum, weight, mq135, mq3, warming_up} tới server mỗi 3 s,
 * hiện kết quả server trả về (TUOI / SAP HONG / HONG) lên LCD và OLED.
 * Board: "ESP32 Dev Module". KHÔNG dùng file này cho ESP32-CAM (dùng esp32_cam_voc).
 *
 * Chân (khớp sơ đồ mạch):
 *   LCD + OLED (chung I2C): SDA = D21, SCL = D22  (LCD 0x27, OLED 0x3C)
 *   DHT22 out = D4 | HX711 DT = D16, SCK = D17
 *   MQ-135 AO = D34, MQ-3 AO = D35 (qua cầu chia áp 10k/20k)
 *
 * Thư viện: DHT sensor library, Adafruit Unified Sensor, HX711 (bogde), LiquidCrystal I2C,
 *   ArduinoJson, Adafruit SSD1306, Adafruit GFX.
 *
 * Lệnh Serial (115200, Newline): s = in giá trị | b = lấy mức khí hiện tại làm nền
 *   t = tare cân (bàn cân trống) | k500 = hiệu chuẩn cân với vật 500 g
 */
#define SIMULATION 0  // 1 = chạy trên Wokwi, 0 = mạch thật

#include <WiFi.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <Preferences.h>
#include <LiquidCrystal_I2C.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <HX711.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ====== SỬA CHO ĐÚNG ======
const char *WIFI_SSID = "TEN_WIFI";  // WiFi 2.4 GHz, cùng mạng với laptop
const char *WIFI_PASS = "MAT_KHAU_WIFI";
const char *SERVER_URL = "http://192.168.1.10:8000/api/sensor";  // IP laptop
const uint8_t LCD_ADDR = 0x27;   // không hiện chữ thì thử 0x3F
const uint8_t OLED_ADDR = 0x3C;  // không sáng thì thử 0x3D
// ===========================

#define I2C_SDA 21
#define I2C_SCL 22
#define DHT_PIN 4
#define HX_DT 16
#define HX_SCK 17
#define MQ135_PIN 34
#define MQ3_PIN 35

#if SIMULATION
const unsigned long WARMUP_MS = 5000;
#else
const unsigned long WARMUP_MS = 120000;  // MQ cần ~2 phút làm nóng
#endif
const unsigned long SEND_INTERVAL_MS = 3000;

LiquidCrystal_I2C lcd(LCD_ADDR, 16, 2);
Adafruit_SSD1306 oled(128, 64, &Wire, -1);
bool oledOk = false;
DHT dht(DHT_PIN, DHT22);
HX711 hx;
Preferences prefs;
float hxScale = 420.0;  // mặc định, ghi đè bằng lệnh k<gram>
int mqBase135 = 0;
unsigned long lastSend = 0;

void lcdPrint(const String &l1, const String &l2) {
  lcd.setCursor(0, 0); lcd.print(l1.substring(0, 16)); for (int i = l1.length(); i < 16; i++) lcd.print(' ');
  lcd.setCursor(0, 1); lcd.print(l2.substring(0, 16)); for (int i = l2.length(); i < 16; i++) lcd.print(' ');
}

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

int readAdc(int pin) {
  long sum = 0;
  for (int i = 0; i < 20; i++) { sum += analogRead(pin); delay(2); }
  return sum / 20;
}

bool connectWifi(unsigned long timeoutMs) {
  if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.mode(WIFI_STA);
#if SIMULATION
  WiFi.begin("Wokwi-GUEST", "", 6);  // WiFi ảo của Wokwi
#else
  WiFi.begin(WIFI_SSID, WIFI_PASS);
#endif
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) delay(200);
  return WiFi.status() == WL_CONNECTED;
}

float readWeight() {
  if (!hx.wait_ready_timeout(500)) return NAN;  // HX711 lấy mẫu 10 lần/giây, chờ tối đa 0,5 s
  return hx.get_units(5);
}

void handleSerial() {
  if (!Serial.available()) return;
  String cmd = Serial.readStringUntil('\n');
  cmd.trim();
  if (cmd == "t") {
    hx.tare(10);
    Serial.println("Da tare can");
  } else if (cmd == "b") {
    mqBase135 = readAdc(MQ135_PIN);
    prefs.putInt("mqbase", mqBase135);
    Serial.printf("Muc khi nen MQ-135 = %d\n", mqBase135);
  } else if (cmd.startsWith("k") && cmd.length() > 1) {
    float grams = cmd.substring(1).toFloat();
    if (grams > 0) {
      hx.set_scale(1);
      float raw = hx.get_units(10);  // đã trừ offset khi tare
      hxScale = raw / grams;
      hx.set_scale(hxScale);
      prefs.putFloat("hxscale", hxScale);
      Serial.printf("He so can = %.2f (da luu)\n", hxScale);
    }
  } else if (cmd == "s") {
    Serial.printf("T=%.1f H=%.0f W=%.1fg MQ135=%d MQ3=%d IP=%s\n", dht.readTemperature(), dht.readHumidity(),
                  readWeight(), readAdc(MQ135_PIN), readAdc(MQ3_PIN), WiFi.localIP().toString().c_str());
  }
}

void sendToServer() {
  float t = dht.readTemperature(), h = dht.readHumidity(), w = readWeight();
  int m135 = readAdc(MQ135_PIN), m3 = readAdc(MQ3_PIN);
  bool warming = millis() < WARMUP_MS;
  Serial.printf("T=%.1f H=%.0f W=%.1f MQ135=%d MQ3=%d\n", t, h, w, m135, m3);

  JsonDocument doc;
  if (isnan(t)) doc["temp"] = nullptr; else doc["temp"] = t;
  if (isnan(h)) doc["hum"] = nullptr; else doc["hum"] = h;
  if (isnan(w)) doc["weight"] = nullptr; else doc["weight"] = w;
  doc["mq135"] = m135;
  doc["mq3"] = m3;
  doc["warming_up"] = warming;
  String body;
  serializeJson(doc, body);

  String l2 = warming ? String("Lam nong MQ...") : String(isnan(t) ? 0 : t, 0) + "C " + String(isnan(h) ? 0 : h, 0) + "% " + String(isnan(w) ? 0 : w, 0) + "g";

  if (WiFi.status() != WL_CONNECTED && !connectWifi(3000)) {
    lcdPrint("WiFi loi", l2);
    oledMsg("WiFi loi", l2);
    return;
  }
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
      lcdPrint(res["line1"] | "", res["line2"] | "");
      oledShow(res["status"] | "UNKNOWN", res["score"] | 0.0f, !res["score"].isNull(), res["line2"] | "");
    }
  } else {
    lcdPrint("Loi server " + String(code), l2);
    oledMsg("Mat ket noi server", l2);
  }
  http.end();
}

void setup() {
  Serial.begin(115200);
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  Wire.begin(I2C_SDA, I2C_SCL);
  lcd.init();
  lcd.backlight();
  lcdPrint("Fruit Freshness", "Khoi dong...");
  oledOk = oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (!oledOk) Serial.println("Khong thay OLED (bo qua)");
  oledMsg("Fruit Freshness", "Khoi dong...");

  dht.begin();
  prefs.begin("fruit", false);
  hxScale = prefs.getFloat("hxscale", hxScale);
  mqBase135 = prefs.getInt("mqbase", 0);
  hx.begin(HX_DT, HX_SCK);
  hx.set_scale(hxScale);
  lcdPrint("Dang tare can...", "Bo trong ban can");
  delay(1500);
  if (hx.wait_ready_timeout(2000)) hx.tare(10);
  else Serial.println("Khong thay HX711 (kiem tra day DT/SCK)");

  lcdPrint("Ket noi WiFi...", WIFI_SSID);
  if (connectWifi(20000)) {
    Serial.print("IP board cam bien: "); Serial.println(WiFi.localIP());
    lcdPrint("WiFi OK", WiFi.localIP().toString());
  } else {
    lcdPrint("WiFi loi", "Kiem tra ten/MK");
  }
  delay(1500);
  lastSend = millis() - SEND_INTERVAL_MS;
}

void loop() {
  handleSerial();
  if (millis() - lastSend >= SEND_INTERVAL_MS) {
    lastSend = millis();
    sendToServer();
  }
}
