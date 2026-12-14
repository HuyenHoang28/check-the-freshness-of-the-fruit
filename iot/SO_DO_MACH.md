# Sơ đồ mạch và đi dây

Hệ thống gồm **hai board chạy song song**, cùng gửi dữ liệu qua WiFi tới laptop. Laptop chạy `iot_server.py` (model CNN + dashboard `http://localhost:8000`).

```mermaid
flowchart LR
    A["ESP32 DevKit<br/>DHT22, HX711 + loadcell, MQ-135, MQ-3<br/>LCD1602 + OLED"] -- "WiFi: POST /api/sensor mỗi 3 s" --> L["Laptop<br/>iot_server.py<br/>model CNN + dashboard"]
    C["ESP32-CAM<br/>chỉ chụp ảnh"] -- "WiFi: laptop GET /capture" --> L
    L -- "kết quả TUOI / SAP HONG / HONG" --> A
```

| Board | Việc | Sketch Arduino | Board chọn trong IDE |
|---|---|---|---|
| ESP32 DevKit | đọc cảm biến, hiện kết quả | [`esp32_sensor_node`](esp32_sensor_node/esp32_sensor_node.ino) | ESP32 Dev Module |
| ESP32-CAM | chụp ảnh cho laptop | [`esp32_cam_capture`](esp32_cam_capture/esp32_cam_capture.ino) | AI Thinker ESP32-CAM |

> Chỉ **một** board được gửi dữ liệu cảm biến lên `/api/sensor` (server giữ một bản dữ liệu duy nhất). Vì vậy ESP32-CAM dùng sketch `esp32_cam_capture` (chỉ chụp ảnh). Hai sketch còn lại (`esp32_cam_all_in_one`, `esp32_cam_voc`) dành cho cách lắp tất cả vào một board ESP32-CAM, **không dùng cùng lúc** với DevKit.

## Sơ đồ đi dây board cảm biến

![Sơ đồ đi dây](images/so_do_day.svg)

Bảng nối từng chân ở Bước 2 bên dưới.

## Linh kiện

ESP32 DevKit, ESP32-CAM kèm đế MB, LCD1602 I2C, màn OLED SSD1306 128x64 I2C (tuỳ chọn), DHT22, HX711, loadcell, MQ-135, MQ-3, 4 điện trở 10 kΩ và 2 điện trở 20 kΩ (hoặc 4 điện trở 10 kΩ nữa), breadboard, dây cắm.

## Bước 1: chia hai thanh nguồn trên breadboard

| Thanh | Lấy từ | Cấp cho |
|---|---|---|
| **5V** | chân `VN` **gần cổng USB-C** (cuối hàng chân trái); GND bên cạnh làm thanh − | LCD, OLED (nếu module chịu 5V), MQ-135, MQ-3 |
| **3V3** | chân `3V3` (cuối hàng chân phải); GND bên cạnh làm thanh − | DHT22, HX711 |

- Board có **hai chân ghi `VN`**: chân gần EN/VP là chân tín hiệu. Chỉ dùng chân `VN` gần cổng USB-C làm 5V. Tên chân này tuỳ phiên bản board, hãy đối chiếu bằng chữ in trên board của bạn.
- Hai thanh + (5V và 3V3) **không được chạm nhau**. Nối GND chung cho mọi linh kiện.

## Bước 2: nối dây board cảm biến (ESP32 DevKit)

| Linh kiện | Chân linh kiện | Nối tới | Kiểm tra |
|---|---|---|---|
| LCD1602 I2C | VCC | thanh **5V** | màn sáng; không có chữ thì vặn biến trở xanh sau lưng LCD |
| | GND | thanh GND | |
| | SDA | `D21` | |
| | SCL | `D22` | |
| OLED SSD1306 (tuỳ chọn) | VCC | thanh 3V3 (hoặc 5V theo module) | nối **chung** SDA/SCL với LCD, địa chỉ khác nhau (OLED `0x3C`, LCD `0x27`) |
| | GND | thanh GND | |
| | SDA / SCL | `D21` / `D22` | |
| DHT22 | + | thanh **3V3** | gõ `s` trong Serial Monitor: nhiệt độ, độ ẩm khác `nan` |
| | out | `D4` | |
| | − | thanh GND | |
| HX711 | VCC | thanh **3V3** | gõ `t`, rồi `k500` với vật 500 g |
| | GND | thanh GND | |
| | DT | `D16` | |
| | SCK | `D17` | |
| Loadcell → HX711 | đỏ / đen / trắng / xanh lá | E+ / E− / A− / A+ | cân ra số âm thì đổi dây trắng và xanh lá |
| MQ-135 (nắp bạc) | VCC | thanh **5V** | cảm biến ấm lên là bình thường |
| | GND | thanh GND | |
| | AO | **qua cầu chia áp** → `D34` | số đo khác 0 và nhỏ hơn 4095 |
| | DO | để trống | |
| MQ-3 (vòng cam) | VCC | thanh **5V** | đưa cồn lại gần, số tăng rõ |
| | GND | thanh GND | |
| | AO | **qua cầu chia áp** → `D35` | |
| | DO | để trống | |

### Cầu chia áp cho MQ (mỗi cảm biến một bộ)

Module MQ chạy 5V nên chân AO có thể ra gần 5V, trong khi chân ESP32 chỉ chịu tối đa 3,3 V.

```
MQ AO ──[ 10 kΩ ]──┬── D34 (MQ-135) hoặc D35 (MQ-3)
                   │
                [ 20 kΩ ]
                   │
                  GND
```

Không có 20 kΩ thì dùng hai điện trở 10 kΩ nối tiếp.

## Bước 3: ESP32-CAM (không nối dây gì với breadboard)

1. Cắm ESP32-CAM lên đế MB, cấp điện bằng cáp micro USB (nguồn 5V đủ dòng, cáp ngắn).
2. Mở `esp32_cam_capture.ino`, điền WiFi, nạp với board **AI Thinker ESP32-CAM**.
3. Mở Serial Monitor (115200 baud), bấm RST, ghi lại dòng `Camera san sang: http://<IP>/capture`.
4. Đặt camera cách quả 20–30 cm, nhìn xuống bàn cân, nền giấy trắng, đủ sáng.

## Bước 4: nạp code board cảm biến

1. Cài thư viện: **DHT sensor library**, **Adafruit Unified Sensor**, **HX711** (bogde), **LiquidCrystal I2C** (Frank de Brabander), **ArduinoJson**, **Adafruit SSD1306**, **Adafruit GFX**.
2. Mở `esp32_sensor_node.ino`, đặt `#define SIMULATION 0`, điền `WIFI_SSID`, `WIFI_PASS` (WiFi 2.4 GHz, cùng mạng với laptop) và `SERVER_URL` (IP laptop, xem bằng `ipconfig`).
3. Chọn **ESP32 Dev Module**, đúng cổng COM, bấm Upload. Báo `Failed to connect` thì giữ nút BOOT khi hiện `Connecting…`.
4. Serial Monitor 115200 (Newline): để bàn cân trống gõ `t`, đặt vật 500 g rồi gõ `k500`.

## Bước 5: chạy hệ thống

```bash
pip install -r requirements.txt
python iot_server.py --cam http://<IP-ESP32-CAM> --flash
```

Trên Windows, nếu server báo lỗi ký tự tiếng Việt, chạy với biến môi trường `PYTHONUTF8=1`.

Mở `http://localhost:8000`, đợi 1–2 phút cho MQ nóng, đặt quả tươi lên cân và giữa khung hình, bấm **Hiệu chuẩn**. Kết quả hiện trên dashboard, LCD và OLED.

## Ba điều tránh để không cháy board

1. **MQ chỉ cắm 5V.** Không cấp 3V3 cho MQ.
2. **AO của MQ phải qua điện trở.** Chưa có điện trở thì để AO trống, không nối thẳng vào chân ESP32.
3. **Tách thanh 5V và 3V3.** Rút USB trước khi cắm hoặc rút dây.

## Lỗi thường gặp

| Hiện tượng | Cách xử lý |
|---|---|
| Server không nhận dữ liệu cảm biến (`sensor` trống) | `SERVER_URL` sai IP laptop (đổi sau khi router cấp IP mới), hoặc firewall chặn cổng 8000 |
| Serial in `POST ... -> -1` | Sai IP, hoặc server chưa chạy |
| Serial in `POST ... -> -4` hoặc `-11` | Board không tới được laptop: kiểm tra cùng WiFi, router có bật cách ly thiết bị không |
| `weight` lúc có lúc `null` | Dây DT/SCK/VCC của HX711 lỏng, hoặc dây loadcell hàn chưa chắc |
| Dashboard báo `cam_error: timed out` | ESP32-CAM treo hoặc mất WiFi (thường do thiếu nguồn); bấm RST, kiểm tra IP |
| Kết quả ảnh lệch so với thực tế | Model train bằng ảnh nền trơn; dùng nền trắng, đủ sáng, hoặc fine-tune bằng ảnh chụp từ chính camera (`--save-images`) |

Hướng dẫn đầy đủ hơn (mô phỏng Wokwi, hiệu chuẩn, cách tính điểm hỏng): [`HUONG_DAN_IOT.md`](HUONG_DAN_IOT.md).
