# Hướng dẫn IoT: Kiểm tra độ tươi hoa quả

Hệ thống kết hợp **AI nhận diện ảnh** (model MobileNetV2 có sẵn trong `results/`) với **cảm biến** để đánh giá quả: TƯƠI / SẮP HỎNG / ĐÃ HỎNG.

| Nguồn dữ liệu | Linh kiện | Ý nghĩa |
|---|---|---|
| Ảnh | Webcam laptop (sau này: ESP32-CAM) | Vỏ quả đổi màu, thâm, mốc |
| Khí NH₃ / VOC | MQ-135 | Quả thối sinh khí mùi hôi |
| Khí ethanol | MQ-3 | Quả chín nẫu, lên men sinh cồn |
| Khối lượng | Loadcell + HX711 | Quả mất nước → nhẹ dần, héo |
| Nhiệt độ, độ ẩm | DHT22 | Điều kiện bảo quản |
| Hiển thị | LCD1602 I2C | Kết quả ngay tại thiết bị |

## 0. Kiến trúc

**Giai đoạn 1 (hiện tại):**

```
[DHT22, MQ-135, MQ-3, HX711] → ESP32 ──WiFi, HTTP POST mỗi 3 s──→ Laptop: iot_server.py ← Webcam laptop
                                 ↑                                     │ chạy model CNN
                                 └──── kết quả (2 dòng) → LCD1602 ─────┘ dashboard: http://localhost:8000
```

**Giai đoạn 2:** thay webcam bằng ESP32-CAM (code có sẵn trong `iot/esp32_cam_capture/`), server chỉ cần chạy với `--cam http://<ip-cam>`.

**Cách tính điểm hỏng (0–100%)** trong `iot_server.py`:

```
điểm = 0.6 × P(hỏng theo ảnh) + 0.3 × điểm khí + 0.1 × điểm hao hụt khối lượng
  < 40%  → TƯƠI     40–65% → SẮP HỎNG     ≥ 65% → ĐÃ HỎNG
```

- P(hỏng theo ảnh) = tổng xác suất 3 lớp `rotten*` của model.
- Điểm khí = mức tăng ADC của MQ so với lúc hiệu chuẩn, chia cho 600 (lấy max của 2 cảm biến).
- Điểm khối lượng = % hao hụt so với lúc hiệu chuẩn, chia cho 8%.
- Thiếu nguồn nào (ví dụ chưa hiệu chuẩn) thì các trọng số còn lại được chia lại.
- Các con số 0.6 / 0.3 / 0.1, 600, 8%, 40% / 65% là giá trị khởi đầu: **chỉnh lại sau khi đo quả thật** (đầu file `iot_server.py`).

---

## 1. Mô phỏng trên Wokwi

Wokwi không có cảm biến MQ-135 / MQ-3, nên dùng **2 biến trở** để giả lập nồng độ khí (vặn càng nhiều = khí càng nhiều).

1. Vào <https://wokwi.com> → đăng nhập → **New Project** → **ESP32**.
2. Tab `sketch.ino`: xóa hết, dán nội dung `iot/esp32_sensor_node/esp32_sensor_node.ino`.
   Kiểm tra dòng `#define SIMULATION 1`.
3. Tab `diagram.json`: xóa hết, dán nội dung `iot/esp32_sensor_node/diagram.json`.
   Mạch sẽ hiện ra đủ ESP32, DHT22, HX711, LCD1602 I2C, 2 biến trở. Kéo các linh kiện cho gọn nếu bị chồng lên nhau.
4. Thêm thư viện: bấm dấu **▾** cạnh tab → **New file…** → đặt tên `libraries.txt` → dán nội dung `iot/esp32_sensor_node/libraries.txt`
   (hoặc tab **Library Manager** → thêm DHT sensor library, Adafruit Unified Sensor, HX711, LiquidCrystal I2C, ArduinoJson).
5. **Trước khi chạy**, vặn 2 biến trở về mức thấp (mức "khí sạch").
6. Bấm ▶ **Start**. LCD hiện: `Dang tare can...` → `Ket noi WiFi...` → đếm ngược làm nóng 5 s → kết quả.

**Thử nghiệm trong mô phỏng:**

| Thao tác | LCD hiển thị |
|---|---|
| Bấm vào HX711, kéo thanh trượt lên ~0.15 kg | dòng 2: `... 150g`, dòng 1 hết `Dat qua len can` |
| Vặn biến trở MQ-135 hoặc MQ-3 lên một chút (+300 ADC) | `SAP HONG +3xx` |
| Vặn mạnh hơn (+600 ADC) | `DA HONG +6xx` |
| Bấm vào DHT22, đổi nhiệt độ / độ ẩm | dòng 2 thay đổi |

Lệnh trong Serial Monitor (ô nhập phía dưới): `s` in giá trị, `b` lấy mức khí hiện tại làm nền, `t` tare cân, `k500` hiệu chuẩn cân với vật 500 g.

> Ở Wokwi trên trình duyệt, ESP32 ảo không gọi được tới laptop, nên chạy **chế độ offline** (chỉ đánh giá bằng khí). Phần AI ảnh chạy khi lắp mạch thật. Chụp màn hình mạch Wokwi và LCD ở 3 trạng thái để đưa vào báo cáo.

---

## 2. Lắp mạch thật

### Sơ đồ chân

| Linh kiện | Chân linh kiện | Nối tới ESP32 |
|---|---|---|
| LCD1602 I2C | GND / VCC / SDA / SCL | GND / **5V (VIN)** / GPIO21 / GPIO22 |
| DHT22 (module 3 chân) | + / out / − | 3V3 / GPIO4 / GND |
| HX711 | VCC / DT (DOUT) / SCK / GND | 3V3 / GPIO16 / GPIO17 / GND |
| MQ-135 | VCC / GND / AO | **5V (VIN)** / GND / GPIO34 **qua cầu chia áp** |
| MQ-3 | VCC / GND / AO | **5V (VIN)** / GND / GPIO35 **qua cầu chia áp** |
| Loadcell → HX711 | Đỏ / Đen / Trắng / Xanh lá | E+ / E− / A− / A+ |

Chân DO của module MQ để trống (không dùng).

### ⚠️ Cầu chia áp cho MQ (bắt buộc)

Module MQ chạy 5V nên chân AO có thể ra tới gần 5V, trong khi chân ADC của ESP32 chỉ chịu **tối đa 3.3V**. Mỗi cảm biến cần 2 điện trở:

```
MQ AO ──[ 10kΩ ]──┬── GPIO34 (hoặc 35)
                  │
               [ 20kΩ ]
                  │
                 GND
```

5V × 20/(10+20) ≈ 3.3V. Không có 20kΩ thì dùng 2 điện trở 10kΩ nối tiếp. Bộ linh kiện trong ảnh chưa có điện trở, cần mua thêm (vài nghìn đồng).

### Lưu ý khi lắp

- **Hàn header cho HX711**: thanh header rời trong ảnh phải hàn vào HX711 thì mới cắm breadboard/dây được. Dây loadcell cũng nên hàn chắc vào E+/E−/A−/A+.
- **Board ESP32 rất rộng**: cắm lên breadboard sẽ chiếm gần hết 2 nửa. Cách hay dùng: cắm ESP32 vắt ngang rãnh giữa, đi dây ra từ hàng còn trống, hoặc dùng dây cái–đực nối trực tiếp vào chân ESP32.
- Nối **GND chung** cho tất cả linh kiện; dùng thanh nguồn +/− của breadboard: một thanh 5V (từ VIN), một thanh 3V3.
- Hai cảm biến MQ có dây nhiệt tiêu thụ ~150 mA mỗi cái và **rất nóng** khi chạy. Nếu ESP32 hay reset hoặc WiFi chập chờn, cắm USB vào củ sạc 5V/2A thay vì cổng laptop.
- Loadcell: bắt vít 1 đầu xuống đế, đầu kia đỡ một tấm đặt quả, mũi tên trên thanh hướng xuống, giữa thanh không được chạm đế.
- Hai module MQ trông giống nhau: **đọc chữ in trên thân cảm biến** để biết cái nào là MQ-135 / MQ-3. Cảm biến MQ mới nên cấp điện **24 giờ** (burn-in) lần đầu để giá trị ổn định.
- Để ra kết quả khí rõ, đặt quả và 2 cảm biến MQ trong một **hộp nhựa có nắp** (khí tích tụ lại), DHT22 cũng đặt trong hộp.

---

## 3. Nạp code lên ESP32 thật

1. Cài **Arduino IDE 2**. Vào *File → Preferences → Additional boards manager URLs*, thêm:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
   Rồi *Boards Manager* → cài **esp32 by Espressif Systems**.
2. *Library Manager* → cài: **DHT sensor library** (Adafruit) + **Adafruit Unified Sensor**, **HX711** (Bogdan Necula), **LiquidCrystal I2C** (Frank de Brabander), **ArduinoJson** (Benoit Blanchon).
3. Mở `iot/esp32_sensor_node/esp32_sensor_node.ino`, sửa:
   ```cpp
   #define SIMULATION 0
   const char *WIFI_SSID = "Tên WiFi";      // WiFi 2.4 GHz, không phải 5 GHz
   const char *WIFI_PASS = "Mật khẩu";
   const char *SERVER_URL = "http://192.168.x.x:8000/api/sensor";  // IP laptop
   ```
   IP laptop: mở CMD, gõ `ipconfig`, xem dòng *IPv4 Address* của card WiFi. ESP32 và laptop phải **cùng một mạng WiFi** (có thể dùng hotspot điện thoại).
4. *Tools → Board* → **ESP32 Dev Module**; *Tools → Port* → chọn cổng COM của ESP32.
   Không thấy cổng COM: cài driver **CH340** hoặc **CP210x** (xem tên chip cạnh cổng USB-C trên board).
5. Bấm **Upload**. Nếu báo `Failed to connect... Timed out`: giữ nút **BOOT** trên board khi thấy `Connecting....`, nhả ra khi bắt đầu nạp.
6. Mở Serial Monitor 115200 baud, chọn *Newline*: sẽ thấy IP của ESP32 và giá trị cảm biến mỗi 3 giây.

**LCD sáng nhưng không có chữ** → vặn biến trở xanh sau lưng LCD (độ tương phản). Vẫn không có → đổi `LCD_ADDR` thành `0x3F`.

### Hiệu chuẩn cân (làm 1 lần)

1. Để trống bàn cân, gõ `t` (tare).
2. Đặt vật đã biết khối lượng (ví dụ chai nước 500 ml ≈ 500 g, hoặc cân trước bằng cân nhà bếp).
3. Gõ `k500` (thay 500 bằng số gram của vật). Hệ số được lưu vào bộ nhớ, lần sau bật lại không cần làm lại.
4. Gõ `s` để kiểm tra lại khối lượng.

---

## 4. Chạy server trên laptop (dùng webcam)

```bash
cd check-the-freshness-of-the-fruit
.\.venv\Scripts\Activate.ps1          # môi trường đã tạo theo README
python iot_server.py                  # webcam số 0
python iot_server.py --webcam 1       # nếu dùng camera USB khác
python iot_server.py --save-images    # lưu ảnh vào captures/ để làm thêm dataset
```

- Không cần cài thêm thư viện nào ngoài `requirements.txt`.
- Lần đầu chạy, Windows hỏi tường lửa → **Allow access** cho Python (cả *Private network*), nếu không ESP32 sẽ không gửi được dữ liệu tới.
- Mở trình duyệt: <http://localhost:8000> để xem dashboard (ảnh, xác suất từng lớp, giá trị cảm biến, kết luận). Điện thoại cùng WiFi mở được `http://<IP-laptop>:8000`.

**Quy trình đo một quả:**

1. Bật ESP32, chờ hết thời gian làm nóng MQ (LCD: `Lam nong MQ...`, khoảng 1 phút).
2. Đặt một quả **tươi** lên cân, trong khung vuông của camera, nền trơn sáng màu, đủ ánh sáng.
3. Bấm **Hiệu chuẩn** trên dashboard: lưu mức khí nền và khối lượng ban đầu.
4. Từ đó LCD và dashboard hiện kết luận. Đổi sang quả hỏng để so sánh, hoặc để nguyên quả vài ngày để theo dõi quá trình hỏng.
5. Mọi lần đo được ghi vào `iot_log.csv` (thời gian, nhiệt độ, độ ẩm, khối lượng, MQ, kết quả AI, điểm, trạng thái), mở bằng Excel để vẽ biểu đồ cho báo cáo.

Chỉ muốn thử AI ảnh nhanh, không cần ESP32: `python webcam.py` như hướng dẫn trong README.

---

## 5. Giai đoạn 2: ESP32-CAM

ESP32-CAM không có cổng USB, cần một trong hai:

- **Đế nạp ESP32-CAM-MB** (cắm ESP32-CAM lên là có cổng micro USB) — cách dễ nhất; hoặc
- **Mạch USB–TTL (CH340/CP2102)**: 5V→5V, GND→GND, TX→U0R, RX→U0T, nối **IO0 với GND** khi nạp, nạp xong bỏ nối IO0–GND rồi bấm RST.

Các bước:

1. Mở `iot/esp32_cam_capture/esp32_cam_capture.ino`, sửa tên và mật khẩu WiFi.
2. *Tools → Board* → **AI Thinker ESP32-CAM**, PSRAM: *Enabled*. Upload.
3. Serial Monitor hiện `Camera san sang: http://192.168.x.y/capture`; mở địa chỉ đó trên trình duyệt để xem thử.
4. Chạy server với camera mới:
   ```bash
   python iot_server.py --cam http://192.168.x.y --flash
   ```

Cấp nguồn ESP32-CAM bằng **5V ổn định** (≥ 1A); nguồn yếu sẽ báo lỗi `Brownout detector` hoặc `Camera init failed`.

---

## 6. Lưu ý về độ chính xác (nên ghi vào báo cáo)

- Model chỉ được huấn luyện cho **táo, chuối, cam**. Quả khác sẽ bị đoán nhầm sang một trong 3 loại này.
- Ảnh dataset Kaggle chụp nền trơn, đủ sáng. Ảnh webcam/ESP32-CAM khác điều kiện nên độ chính xác thực tế thấp hơn con số 99% trên tập test. Cách cải thiện: chạy server với `--save-images`, chụp 50–100 ảnh mỗi lớp bằng chính camera của mình, chia vào thư mục `freshapples/`, `rottenapples/`… và fine-tune lại bằng `train_kaggle.ipynb`.
- Cảm biến MQ chỉ cho giá trị **tương đối** (không phải ppm chính xác), bị ảnh hưởng bởi nhiệt độ và độ ẩm, nên hệ thống so sánh với mức nền lúc hiệu chuẩn thay vì dùng ngưỡng tuyệt đối.
- Khối lượng thay đổi chậm (theo ngày), phù hợp cho theo dõi dài hạn hơn là đo nhanh.

## 7. Lỗi thường gặp

| Hiện tượng | Cách xử lý |
|---|---|
| LCD hiện số liệu nhưng không có kết luận AI | ESP32 chưa gửi được tới server: kiểm tra `SERVER_URL`, cùng WiFi, tường lửa Windows |
| Serial in `Gui server loi: -1` | Sai IP laptop hoặc server chưa chạy |
| Nhiệt độ / độ ẩm hiện `nan` | Sai chân DATA của DHT22 hoặc lỏng dây |
| Cân nhảy số hoặc âm | Gõ `t` khi bàn cân trống; kiểm tra dây loadcell; loadcell phải được bắt vít chắc |
| Giá trị MQ = 4095 | Thiếu cầu chia áp hoặc nối nhầm chân |
| Giá trị MQ = 0 | Module chưa có nguồn 5V hoặc nối nhầm chân DO |
| ESP32 reset liên tục | Nguồn USB yếu, dùng củ sạc 5V/2A |
| Webcam không mở | `python iot_server.py --webcam 1` hoặc tắt ứng dụng khác đang dùng camera |
