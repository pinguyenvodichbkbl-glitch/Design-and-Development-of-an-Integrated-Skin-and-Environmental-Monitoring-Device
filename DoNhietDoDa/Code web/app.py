import json
from collections import deque
from datetime import datetime
from math import isfinite
from pathlib import Path
from threading import Lock

from flask import Flask, jsonify, request, render_template
from flask_cors import CORS

APP_DIR = Path(__file__).resolve().parent
HISTORY_FILE = APP_DIR / "history.json"
ALERT_THRESHOLD = 38.0
MAX_HISTORY_RECORDS = 100
SENSOR_FIELDS = ("surface_temp", "air_temp", "humidity")

app = Flask(__name__)
CORS(app)

history_lock = Lock()
history_records = deque(maxlen=MAX_HISTORY_RECORDS)
empty_measurement = {
    "surface_temp": None,
    "air_temp": None,
    "humidity": None,
    "is_alert": False,
    "status_text": "Chờ tín hiệu từ ESP32",
    "last_updated": None,
    "device_online": False,
}


def load_history_from_disk():
    try:
        with HISTORY_FILE.open("r", encoding="utf-8") as file:
            records = json.load(file)
    except FileNotFoundError:
        return
    except (OSError, ValueError):
        app.logger.exception("Không thể đọc file lịch sử")
        return

    if not isinstance(records, list):
        app.logger.warning("File lịch sử phải chứa một danh sách")
        return

    history_records.extend(record for record in records if isinstance(record, dict))


def save_history_to_disk(records):
    temp_file = HISTORY_FILE.with_suffix(".json.tmp")
    with temp_file.open("w", encoding="utf-8") as file:
        json.dump(list(records), file, ensure_ascii=False, indent=2)
    temp_file.replace(HISTORY_FILE)


@app.get("/")
def serve_frontend():
    return render_template("index.html")

@app.post("/api/measure")
def receive_from_esp32():
    payload = request.get_json(silent=True)
    if not isinstance(payload, dict):
        return jsonify(status="error", message="Payload phải là một đối tượng JSON"), 400

    missing = [field for field in SENSOR_FIELDS if field not in payload]
    if missing:
        return jsonify(
            status="error",
            message=f"Thiếu trường dữ liệu: {', '.join(missing)}",
        ), 400

    try:
        values = [payload[field] for field in SENSOR_FIELDS]
        if any(isinstance(value, bool) for value in values):
            raise ValueError("Giá trị cảm biến không thể là true hoặc false")
        surface_c, air_c, humidity = map(float, values)
        if not all(map(isfinite, (surface_c, air_c, humidity))):
            raise ValueError("Giá trị cảm biến phải là số hữu hạn")
    except (TypeError, ValueError, OverflowError):
        return jsonify(status="error", message="Giá trị cảm biến không hợp lệ"), 400

    surface_c = round(surface_c, 2)
    air_c = round(air_c, 1)
    humidity = round(humidity, 1)
    is_alert = surface_c > ALERT_THRESHOLD

    with history_lock:
        now = datetime.now()
        record = {
            "surface_temp": surface_c,
            "air_temp": air_c,
            "humidity": humidity,
            "is_alert": is_alert,
            "status_text": "CANH BAO: NHIET CAO" if is_alert else "Binh thuong",
            "timestamp": now.strftime("%H:%M:%S"),
            "last_updated": now.strftime("%H:%M:%S %d/%m/%Y"),
            "device_online": True,
        }
        updated_history = history_records.copy()
        updated_history.append(record)
        try:
            save_history_to_disk(updated_history)
        except OSError:
            app.logger.exception("Không thể lưu file lịch sử")
            return jsonify(status="error", message="Không thể lưu lịch sử đo"), 500
        history_records.append(record)

    print(
        f"[{record['last_updated']}] ESP32 -> Bề mặt: {surface_c}°C | "
        f"Không khí: {air_c}°C | Độ ẩm: {humidity}% | Alert: {is_alert}"
    )
    return jsonify(status="success", recorded=record), 200


@app.get("/api/data")
def get_latest_data():
    with history_lock:
        latest = empty_measurement.copy()
        if history_records:
            latest.update(history_records[-1])
    return jsonify(latest), 200


@app.get("/api/history")
def get_history_data():
    with history_lock:
        records = list(history_records)
    return jsonify(count=len(records), records=records), 200


@app.delete("/api/history")
def clear_history_data():
    with history_lock:
        try:
            save_history_to_disk([])
        except OSError:
            app.logger.exception("Không thể xóa file lịch sử")
            return jsonify(status="error", message="Không thể xóa lịch sử đo"), 500
        history_records.clear()
        empty_measurement["status_text"] = "Đã xóa lịch sử • Chờ tín hiệu mới"
    return jsonify(status="success", message="Đã xóa lịch sử đo"), 200


load_history_from_disk()

if __name__ == "__main__":
    app.run(host="0.0.0.0", port=5000, debug=False)