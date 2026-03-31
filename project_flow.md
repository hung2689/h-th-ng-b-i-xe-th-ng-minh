# 🚗 Flow Hoạt Động - Hệ Thống Bãi Đậu Xe Thông Minh

## 📐 Kiến Trúc Tổng Quan

```mermaid
graph TB
    subgraph HW["🔲 PHẦN CỨNG (ESP32)"]
        RFID["📱 RFID RC522"]
        SENSORS["🌡️ Cảm biến"]
        SERVO["⚙️ Servo Gate"]
        LEDS["💡 LEDs + Buzzer"]
        BTN["🔘 Nút nhấn"]
    end

    subgraph PC["💻 MÁY TÍNH (Python)"]
        CAM["📷 Camera"]
        OCR["🔍 Tesseract OCR"]
        PLATE["🚗 Nhận diện biển số"]
    end

    subgraph WEB["🌐 WEB DASHBOARD"]
        DASH["📊 Giám sát realtime"]
        LOGS["📝 Lịch sử"]
        CTRL["🎛️ Điều khiển"]
    end

    subgraph CLOUD["☁️ FIREBASE"]
        DB["🔥 Realtime Database"]
    end

    HW <-->|"đọc/ghi dữ liệu"| DB
    PC <-->|"đọc/ghi dữ liệu"| DB
    WEB <-->|"lắng nghe realtime"| DB
```

---

## 🧩 3 Thành Phần Chính

| File | Vai trò | Chạy ở đâu |
|------|---------|-------------|
| [codeESP.ino](file:///c:/Users/ASUS/OneDrive/Desktop/BIENSOXE/codeESP/codeESP.ino) | Điều khiển phần cứng (RFID, cảm biến, servo, LED) | ESP32 |
| [program.py](file:///c:/Users/ASUS/OneDrive/Desktop/BIENSOXE/program.py) | Nhận diện biển số xe qua camera + OCR | Máy tính (Python) |
| [webbienxoxe.html](file:///c:/Users/ASUS/OneDrive/Desktop/BIENSOXE/webbienxoxe.html) | Dashboard giám sát realtime | Trình duyệt web |

> [!IMPORTANT]
> Cả 3 thành phần giao tiếp với nhau **gián tiếp** qua **Firebase Realtime Database** — không kết nối trực tiếp.

---

## 🔄 FLOW XE VÀO BÃI

Đây là luồng chính khi một xe muốn vào bãi đậu:

```mermaid
sequenceDiagram
    participant Driver as 🚗 Tài xế
    participant RFID as 📱 RFID Reader
    participant ESP as 🔲 ESP32
    participant FB as ☁️ Firebase
    participant PY as 💻 Python (Camera)
    participant WEB as 🌐 Dashboard

    Driver->>RFID: 1. Quẹt thẻ RFID
    RFID->>ESP: 2. Đọc UID thẻ
    ESP->>FB: 3. Ghi: waiting_plate=true, status=0
    ESP->>ESP: 4. Mở cổng (Servo 0°→90°)
    ESP->>ESP: 5. Bật LED xanh
    Note over ESP: Chờ 2 giây rồi đóng cổng

    PY->>PY: 6. Camera phát hiện biển số (Haar Cascade)
    PY->>PY: 7. Nhấn 'S' → chụp ảnh → OCR (Tesseract)
    PY->>FB: 8. Ghi: number_plate="59A-123.45", waiting_plate=false
    FB-->>WEB: 9. Dashboard cập nhật realtime
```

### Chi tiết từng bước:

**Bước 1-3: Quẹt thẻ RFID**
- Tài xế quẹt thẻ RFID tại cổng
- ESP32 đọc UID (ví dụ: `A1B2C3D4`)
- Kiểm tra UID trên Firebase:
  - **Nếu UID mới** → tạo record mới: `{uid, status:0, waiting_plate:true, date_in}`
  - **Nếu UID đã có, status=1** (xe đã ra trước đó) → cập nhật lại status=0

**Bước 4-5: Mở cổng**
- Servo quay từ 0° → 90° (mở barrie)
- LED xanh bật
- Chờ 2 giây → Servo quay về 0° (đóng barrie)
- LED xanh tắt, LED đỏ bật

**Bước 6-8: Nhận diện biển số**
- `program.py` chạy trên PC, mở camera
- Dùng **Haar Cascade** phát hiện vùng biển số trên video
- Khi operator nhấn phím `S`:
  - Chụp ảnh biển số → lưu `images/numberplate.jpg`
  - Dùng **Tesseract OCR** đọc text từ ảnh
  - Regex lọc format biển số: `59A-123.45`
  - Ghi biển số vào Firebase, gắn với UID thẻ RFID đang chờ (`waiting_plate=true`)

---

## 🔄 FLOW XE RA KHỎI BÃI

```mermaid
sequenceDiagram
    participant Driver as 🚗 Tài xế
    participant RFID as 📱 RFID Reader
    participant ESP as 🔲 ESP32
    participant FB as ☁️ Firebase
    participant PY as 💻 Python (Camera)

    Driver->>RFID: 1. Quẹt thẻ RFID (lần 2)
    RFID->>ESP: 2. Đọc UID
    ESP->>FB: 3. Kiểm tra status=0 → Set confirm_plate=true

    PY->>PY: 4. Camera chụp biển số ra
    PY->>PY: 5. OCR → đọc biển số hiện tại
    PY->>FB: 6. Lấy biển số đã lưu từ Firebase

    alt Biển số TRÙNG KHỚP ✅
        PY->>FB: 7a. Set exit_open=true, status=1, date_out
        FB-->>ESP: 8a. ESP đọc exit_open=true
        ESP->>ESP: 9a. Mở cổng cho xe ra
    else Biển số KHÔNG KHỚP ❌
        PY->>FB: 7b. Log cảnh báo
        Note over PY: Không mở cổng!
    end
```

### Logic xác minh:

> [!CAUTION]
> Hệ thống **so sánh biển số lúc vào vs lúc ra** — nếu không khớp, cổng **KHÔNG MỞ**. Đây là cơ chế chống trộm xe.

1. Xe quẹt thẻ RFID lần 2 → ESP32 phát hiện `status=0` (xe đang trong bãi)
2. ESP32 set `confirm_plate=true` trên Firebase
3. Python phát hiện có UID đang chờ xác nhận, chụp biển số xe
4. **So sánh**: biển số OCR hiện tại `==` biển số đã lưu lúc vào?
   - ✅ **Khớp** → Ghi `exit_open=true` → ESP32 đọc được → mở cổng
   - ❌ **Không khớp** → Ghi log cảnh báo → cổng vẫn đóng

---

## 🛡️ FLOW HỆ THỐNG AN TOÀN

ESP32 liên tục đọc cảm biến mỗi **500ms**:

```mermaid
flowchart TD
    READ["📡 Đọc cảm biến mỗi 500ms"] --> FLAME{"🔥 Phát hiện lửa?<br/>(GPIO27 = LOW)"}
    FLAME -->|Có| FIRE_ALERT["🚨 FIRE ALERT<br/>• LED đỏ BẬT<br/>• Buzzer BẬT<br/>• Servo mở cổng 90°<br/>• Ghi Firebase"]
    FLAME -->|Không| GAS{"💨 Phát hiện gas?<br/>(GPIO36 > 2750)"}
    GAS -->|Có| GAS_ALERT["⚠️ GAS ALERT<br/>• LED đỏ BẬT<br/>• Buzzer BẬT<br/>• Ghi Firebase"]
    GAS -->|Không| SAFE["✅ Bình thường<br/>• LED đỏ TẮT<br/>• Buzzer TẮT"]
    SAFE --> LIGHT{"☀️ Trời tối?<br/>(GPIO26 = HIGH)"}
    LIGHT -->|Tối| YELLOW["🟡 LED vàng BẬT"]
    LIGHT -->|Sáng| YELLOW_OFF["LED vàng TẮT"]

    READ --> PARKING["🚗 Đọc IR sensors"]
    PARKING --> IR1{"IR1 (GPIO34)<br/>= LOW?"}
    IR1 -->|Có| SLOT1_OCC["Slot 1: Có xe"]
    IR1 -->|Không| SLOT1_FREE["Slot 1: Trống"]

    READ --> WATER["💧 Đọc mực nước mỗi 1s"]
    WATER --> WATER_CHECK{"> 80%?"}
    WATER_CHECK -->|Có| WATER_WARN["⚠️ Cảnh báo ngập"]
    WATER_CHECK -->|Không| WATER_OK["Bình thường"]
```

---

## 🔘 FLOW NÚT NHẤN MỞ CỔNG THỦ CÔNG

```
Nút nhấn (GPIO32) → Interrupt FALLING → Set cờ buttonPressed = true
→ Loop kiểm tra cờ → Debounce 50ms → Nếu cổng không bận → Mở cổng ngay
```

> [!TIP]
> Nút nhấn sử dụng **interrupt** (ngắt ngoài) nên phản hồi **ngay lập tức**, không cần chờ vòng loop đọc xong cảm biến.

---

## ☁️ CẤU TRÚC FIREBASE DATABASE

```
Firebase Realtime DB
├── ParkingSystem/
│   └── RFID/
│       └── {UID}/
│           ├── uid: "A1B2C3D4"
│           ├── number_plate: "59A-123.45"
│           ├── status: 0 (trong bãi) / 1 (đã ra)
│           ├── waiting_plate: true/false
│           ├── confirm_plate: true/false
│           ├── date_in: "2026-03-31 14:00:00"
│           └── date_out: "2026-03-31 16:30:00"
│
├── Gate/
│   ├── status: "open"/"closed"/"opening"
│   └── exit_open: true/false  ← Python ghi, ESP32 đọc
│
├── Parking/status/
│   ├── slot1: "occupied"/"empty"
│   └── slot2: "occupied"/"empty"
│
├── Warnings/
│   ├── flame: true/false
│   ├── gas: true/false
│   ├── gas_value: 2800
│   └── light: true/false
│
├── WaterSensor/
│   ├── level: 3200 (raw ADC)
│   ├── percentage: 78
│   └── status: "normal"/"critical_high"
│
├── GasSensor/
│   ├── value: 1500
│   ├── threshold: 2750
│   └── detected: false
│
├── Logs/{timestamp}/
│   ├── uid: "A1B2C3D4"
│   ├── message: "🔓 Cổng đã mở"
│   └── timestamp: "2026-03-31 14:00:00"
│
└── System/ESP32/heartbeat/
    ├── last_seen: "2026-03-31 14:00:00"
    ├── rssi: -45
    └── ip: "192.168.1.100"
```

---

## 🌐 WEB DASHBOARD

[webbienxoxe.html](file:///c:/Users/ASUS/OneDrive/Desktop/BIENSOXE/webbienxoxe.html) lắng nghe Firebase **realtime** và hiển thị:

| Panel | Dữ liệu | Nguồn Firebase |
|-------|----------|----------------|
| 📊 Cảm biến | Lửa, Gas, Ánh sáng, Mực nước | `/Warnings`, `/WaterSensor` |
| 🅿️ Bãi đỗ | Slot 1 & 2 (trống/có xe) | `/Parking/status` |
| 📋 Bảng xe | UID, biển số, giờ vào, trạng thái | `/ParkingSystem/RFID` |
| 📝 Log | 50 hoạt động gần nhất | `/Logs` |
| ⏰ Thời gian | Đồng hồ hệ thống | Client-side |

---

## 🔁 Tóm Tắt Luồng Hoàn Chỉnh

```
1. ESP32 khởi động → Kết nối WiFi → Firebase → NTP → RFID → Servo
2. Loop chính chạy liên tục:
   ├── [Ưu tiên 1] Kiểm tra nút nhấn (interrupt)
   ├── [Mỗi 500ms] Đọc tất cả cảm biến → xử lý cảnh báo
   ├── [Mỗi 1s]    Đọc mực nước
   ├── [Mỗi 5s]    Gửi heartbeat
   ├── [Mỗi 2s]    Kiểm tra exit_open (Python bảo mở cổng)
   └── [Liên tục]  Kiểm tra thẻ RFID mới

3. Python chạy song song trên PC:
   └── Camera → Haar Cascade → Phím 'S' → OCR → Ghi Firebase

4. Web Dashboard mở trên trình duyệt:
   └── Firebase onValue() → Cập nhật UI realtime
```
