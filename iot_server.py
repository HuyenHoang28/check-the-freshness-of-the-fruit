"""IoT server kiểm tra độ tươi hoa quả.

- Nhận dữ liệu cảm biến từ ESP32 (POST /api/sensor, JSON).
- Định kỳ lấy ảnh từ webcam laptop (hoặc ESP32-CAM: http://<ip-cam>/capture)
  và chạy model CNN.
- Kết hợp ảnh + khí + khối lượng thành một điểm hỏng (0..1) và trả kết quả
  về cho ESP32 để hiện lên LCD.
- Dashboard: http://localhost:8000
- Ghi log vào iot_log.csv (dùng để vẽ biểu đồ trong báo cáo).

Ví dụ:
    python iot_server.py                       # webcam laptop (camera 0)
    python iot_server.py --webcam 1            # camera USB khác
    python iot_server.py --cam http://192.168.1.20 --flash   # ESP32-CAM (giai đoạn sau)
    python iot_server.py --no-cam              # chỉ dùng cảm biến
    thêm --save-images để lưu ảnh chụp vào captures/ (làm dataset)
"""

from __future__ import annotations

import argparse
import csv
import json
import threading
import time
import urllib.request
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import cv2
import numpy as np

PROJECT_ROOT = Path(__file__).resolve().parent
CALIBRATION_PATH = PROJECT_ROOT / "iot_calibration.json"
LOG_PATH = PROJECT_ROOT / "iot_log.csv"
CAPTURE_DIR = PROJECT_ROOT / "captures"

# ---- Ngưỡng / trọng số (chỉnh lại sau khi thử với quả thật) ----
W_IMAGE, W_GAS, W_WEIGHT = 0.60, 0.30, 0.10
GAS_SPAN = 600          # ADC tăng thêm bao nhiêu so với lúc hiệu chuẩn thì coi là "rất hỏng"
WEIGHT_LOSS_MAX = 8.0   # % hao hụt khối lượng coi là "rất hỏng"
MIN_FRUIT_WEIGHT = 20   # g; nhẹ hơn thì coi như chưa đặt quả
FRESH_BELOW, SPOILED_ABOVE = 0.40, 0.65

VI_FRUIT = {"Apple": "Tao", "Banana": "Chuoi", "Orange": "Cam"}


def clamp01(x: float) -> float:
    return max(0.0, min(1.0, x))


class State:
    def __init__(self) -> None:
        self.lock = threading.Lock()
        self.sensor: dict = {}
        self.sensor_time = 0.0
        self.image: dict = {}
        self.image_time = 0.0
        self.jpeg: bytes | None = None
        self.cam_error = ""
        self.calibration = self._load_calibration()

    @staticmethod
    def _load_calibration() -> dict:
        if CALIBRATION_PATH.is_file():
            return json.loads(CALIBRATION_PATH.read_text(encoding="utf-8"))
        return {}

    def calibrate(self) -> dict:
        """Lưu mức khí nền và khối lượng ban đầu của quả đang đặt trên cân."""
        with self.lock:
            s = self.sensor
            if not s:
                raise ValueError("Chưa nhận được dữ liệu cảm biến nào.")
            self.calibration = {
                "mq135_base": s.get("mq135"),
                "mq3_base": s.get("mq3"),
                "weight0": s.get("weight"),
                "time": datetime.now().isoformat(timespec="seconds"),
            }
            CALIBRATION_PATH.write_text(json.dumps(self.calibration, indent=2), encoding="utf-8")
            return self.calibration


def fuse(sensor: dict, image: dict, calibration: dict, image_fresh: bool) -> dict:
    """Kết hợp các nguồn thành điểm hỏng 0..1 và nhãn trạng thái."""
    parts: dict[str, float] = {}
    weights: dict[str, float] = {}

    weight = sensor.get("weight")
    has_fruit = weight is None or weight >= MIN_FRUIT_WEIGHT

    if image and image_fresh:
        parts["image"] = image["p_rotten"]
        weights["image"] = W_IMAGE

    if calibration and not sensor.get("warming_up"):
        gas = []
        for key in ("mq135", "mq3"):
            base = calibration.get(f"{key}_base")
            if base is not None and sensor.get(key) is not None:
                gas.append(clamp01((sensor[key] - base) / GAS_SPAN))
        if gas:
            parts["gas"] = max(gas)
            weights["gas"] = W_GAS

        w0 = calibration.get("weight0")
        if w0 and weight and w0 >= MIN_FRUIT_WEIGHT:
            loss_pct = max(0.0, (w0 - weight) / w0 * 100)
            parts["weight"] = clamp01(loss_pct / WEIGHT_LOSS_MAX)
            weights["weight"] = W_WEIGHT

    total_w = sum(weights.values())
    score = sum(parts[k] * weights[k] for k in parts) / total_w if total_w else None

    if not has_fruit:
        status = "NO_FRUIT"
    elif score is None:
        status = "UNKNOWN"
    elif score < FRESH_BELOW:
        status = "FRESH"
    elif score < SPOILED_ABOVE:
        status = "WARNING"
    else:
        status = "SPOILED"

    warnings = []
    t, h = sensor.get("temp"), sensor.get("hum")
    if t is not None and t > 30:
        warnings.append("Nhiệt độ cao, quả nhanh hỏng")
    if h is not None and h > 90:
        warnings.append("Độ ẩm quá cao, dễ nấm mốc")
    if sensor.get("warming_up"):
        warnings.append("Cảm biến MQ đang làm nóng")
    if not calibration:
        warnings.append("Chưa hiệu chuẩn: bấm 'Hiệu chuẩn' khi đặt quả tươi")

    return {"score": score, "status": status, "parts": parts, "warnings": warnings}


def lcd_lines(sensor: dict, image: dict, result: dict) -> tuple[str, str]:
    """2 dòng x 16 ký tự, không dấu (LCD1602 không hiển thị tiếng Việt)."""
    status_text = {
        "FRESH": "TUOI",
        "WARNING": "SAP HONG",
        "SPOILED": "DA HONG",
        "NO_FRUIT": "Dat qua len can",
        "UNKNOWN": "Chua du du lieu",
    }[result["status"]]
    fruit = VI_FRUIT.get(image.get("fruit", ""), "") if image else ""
    if result["score"] is not None and result["status"] not in ("NO_FRUIT",):
        line1 = f"{fruit} {status_text} {result['score'] * 100:.0f}%".strip()
    else:
        line1 = status_text
    if sensor.get("warming_up"):
        line2 = "Lam nong MQ..."
    else:
        t, h, w = sensor.get("temp"), sensor.get("hum"), sensor.get("weight")
        line2 = f"{t if t is not None else 0:.0f}C {h if h is not None else 0:.0f}%"
        if w is not None:
            line2 += f" {w:.0f}g"
    return line1[:16], line2[:16]


class Camera(threading.Thread):
    def __init__(self, state: State, source: str | int, interval: float, flash: bool, save_images: bool) -> None:
        """source: số (webcam laptop) hoặc URL của ESP32-CAM."""
        super().__init__(daemon=True)
        self.state, self.source, self.interval = state, source, interval
        self.capture_device = None
        if isinstance(source, int):
            self.capture_device = cv2.VideoCapture(source, cv2.CAP_DSHOW)
            if not self.capture_device.isOpened():
                self.capture_device = cv2.VideoCapture(source)
            if not self.capture_device.isOpened():
                raise RuntimeError(f"Không mở được webcam {source}. Thử --webcam 1")
        self.flash, self.save_images = flash, save_images
        from predict import load_model_and_labels, DEFAULT_LABELS_PATH, DEFAULT_MODEL_PATH

        print("Đang tải model...")
        self.model, self.class_names = load_model_and_labels(DEFAULT_MODEL_PATH, DEFAULT_LABELS_PATH)
        if save_images:
            CAPTURE_DIR.mkdir(exist_ok=True)

    def capture(self) -> bytes:
        if self.capture_device is not None:
            for _ in range(3):  # bỏ vài khung cũ trong bộ đệm
                self.capture_device.grab()
            ok, frame = self.capture_device.read()
            if not ok:
                raise RuntimeError("Không đọc được khung hình từ webcam")
            return cv2.imencode(".jpg", frame, [cv2.IMWRITE_JPEG_QUALITY, 85])[1].tobytes()
        url = f"{str(self.source).rstrip('/')}/capture" + ("?flash=1" if self.flash else "")
        with urllib.request.urlopen(url, timeout=8) as resp:
            return resp.read()

    def predict(self, jpeg: bytes) -> dict:
        from predict import fruit_name
        from webcam import crop_centre_square

        frame = cv2.imdecode(np.frombuffer(jpeg, np.uint8), cv2.IMREAD_COLOR)
        if frame is None:
            raise ValueError("Ảnh JPEG lỗi")
        crop, _ = crop_centre_square(frame)
        rgb = cv2.cvtColor(crop, cv2.COLOR_BGR2RGB)
        x = cv2.resize(rgb, (224, 224), interpolation=cv2.INTER_AREA).astype("float32")
        probs = self.model.predict(np.expand_dims(x, 0), verbose=0)[0]
        idx = int(np.argmax(probs))
        label = self.class_names[idx]
        p_rotten = float(sum(p for n, p in zip(self.class_names, probs) if n.startswith("rotten")))
        return {
            "label": label,
            "fruit": fruit_name(label),
            "confidence": float(probs[idx]),
            "p_rotten": p_rotten,
            "probs": {n: round(float(p), 4) for n, p in zip(self.class_names, probs)},
        }

    def run(self) -> None:
        while True:
            try:
                jpeg = self.capture()
                image = self.predict(jpeg)
                with self.state.lock:
                    self.state.jpeg, self.state.image = jpeg, image
                    self.state.image_time, self.state.cam_error = time.time(), ""
                if self.save_images:
                    name = datetime.now().strftime("%Y%m%d_%H%M%S") + f"_{image['label']}.jpg"
                    (CAPTURE_DIR / name).write_bytes(jpeg)
            except Exception as error:  # camera mất kết nối, timeout...
                with self.state.lock:
                    self.state.cam_error = str(error)
            time.sleep(self.interval)


def current_result(state: State) -> dict:
    with state.lock:
        sensor, image, calibration = dict(state.sensor), dict(state.image), dict(state.calibration)
        image_fresh = time.time() - state.image_time < 30
        cam_error, sensor_age = state.cam_error, time.time() - state.sensor_time
    result = fuse(sensor, image, calibration, image_fresh)
    line1, line2 = lcd_lines(sensor, image if image_fresh else {}, result)
    return {
        **result,
        "line1": line1,
        "line2": line2,
        "sensor": sensor,
        "sensor_age": round(sensor_age, 1) if sensor else None,
        "image": image if image_fresh else {},
        "cam_error": cam_error,
        "calibration": calibration,
    }


def append_log(result: dict) -> None:
    new = not LOG_PATH.is_file()
    s, img = result["sensor"], result["image"]
    with LOG_PATH.open("a", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        if new:
            w.writerow(["time", "temp", "hum", "weight", "mq135", "mq3",
                        "image_label", "p_rotten_image", "score", "status"])
        w.writerow([datetime.now().isoformat(timespec="seconds"), s.get("temp"), s.get("hum"),
                    s.get("weight"), s.get("mq135"), s.get("mq3"), img.get("label", ""),
                    round(img["p_rotten"], 4) if img else "",
                    round(result["score"], 4) if result["score"] is not None else "",
                    result["status"]])


def make_handler(state: State):
    dashboard = (PROJECT_ROOT / "iot" / "dashboard.html").read_bytes()

    class Handler(BaseHTTPRequestHandler):
        def _send(self, code: int, body: bytes, ctype: str) -> None:
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def _json(self, obj, code: int = 200) -> None:
            self._send(code, json.dumps(obj, ensure_ascii=False).encode(), "application/json; charset=utf-8")

        def do_GET(self) -> None:
            if self.path in ("/", "/index.html"):
                self._send(200, dashboard, "text/html; charset=utf-8")
            elif self.path == "/api/status":
                self._json(current_result(state))
            elif self.path.startswith("/latest.jpg"):
                with state.lock:
                    jpeg = state.jpeg
                if jpeg:
                    self._send(200, jpeg, "image/jpeg")
                else:
                    self._send(404, b"no image", "text/plain")
            else:
                self._send(404, b"not found", "text/plain")

        def do_POST(self) -> None:
            if self.path == "/api/sensor":
                try:
                    length = int(self.headers.get("Content-Length", 0))
                    data = json.loads(self.rfile.read(length) or b"{}")
                except (ValueError, json.JSONDecodeError):
                    self._json({"error": "JSON không hợp lệ"}, 400)
                    return
                with state.lock:
                    state.sensor, state.sensor_time = data, time.time()
                result = current_result(state)
                append_log(result)
                self._json({"line1": result["line1"], "line2": result["line2"],
                            "status": result["status"], "score": result["score"]})
            elif self.path == "/api/calibrate":
                try:
                    self._json({"ok": True, "calibration": state.calibrate()})
                except ValueError as error:
                    self._json({"ok": False, "error": str(error)}, 400)
            else:
                self._send(404, b"not found", "text/plain")

        def log_message(self, fmt, *args) -> None:  # bớt log rác trong terminal
            pass

    return Handler


def main() -> None:
    parser = argparse.ArgumentParser(description="IoT server kiểm tra độ tươi hoa quả")
    parser.add_argument("--webcam", type=int, default=0, help="Chỉ số webcam laptop (mặc định 0)")
    parser.add_argument("--cam", help="Địa chỉ ESP32-CAM, vd http://192.168.1.20 (thay cho webcam)")
    parser.add_argument("--no-cam", action="store_true", help="Không dùng camera")
    parser.add_argument("--interval", type=float, default=2.0, help="Số giây giữa 2 lần chụp")
    parser.add_argument("--flash", action="store_true", help="Bật đèn flash khi chụp")
    parser.add_argument("--save-images", action="store_true", help="Lưu ảnh chụp vào captures/")
    parser.add_argument("--port", type=int, default=8000)
    args = parser.parse_args()

    state = State()
    if not args.no_cam:
        source = args.cam if args.cam else args.webcam
        Camera(state, source, args.interval, args.flash, args.save_images).start()

    server = ThreadingHTTPServer(("0.0.0.0", args.port), make_handler(state))
    print(f"Server chạy tại http://localhost:{args.port}  (ESP32 gửi tới http://<IP-laptop>:{args.port}/api/sensor)")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
