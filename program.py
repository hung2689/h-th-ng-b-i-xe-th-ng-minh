import cv2
import datetime
import firebase_admin
from firebase_admin import credentials, db
from pytesseract import pytesseract
from PIL import Image
import re
import time

# === Firebase setup ===
cred = credentials.Certificate(r"C:\Users\ASUS\Downloads\src\biensoxe-86764-firebase-adminsdk-fbsvc-da9510e2c5.json")
firebase_admin.initialize_app(cred, {
    "databaseURL": "https://biensoxe-86764-default-rtdb.firebaseio.com/"
})

# === OCR setup ===
pytesseract.tesseract_cmd = r"C:\Program Files\Tesseract-OCR\tesseract.exe"

def log_to_firebase(uid, message):
    ref = db.reference("Logs")
    log_entry = {
        "timestamp": int(time.time() * 1000),
        "uid": uid,
        "message": message
    }
    ref.push(log_entry)

def clean_number_plate(text):
    text = ''.join(text.split())
    match = re.search(r"([0-9]{2}[A-Z]-[0-9]{3}\.[0-9]{2})", text)
    return match.group(0) if match else None

def get_waiting_uid():
    ref = db.reference("ParkingSystem/RFID")
    data = ref.get()
    if data:
        for uid, value in data.items():
            if value.get("waiting_plate") == True:
                return uid
    return None

def get_confirm_uid():
    ref = db.reference("ParkingSystem/RFID")
    data = ref.get()
    if data:
        for uid, value in data.items():
            if value.get("confirm_plate") == True and value.get("number_plate"):
                return uid, value["number_plate"]
    return None, None

def read_number_plate_from_image(image_path="images/numberplate.jpg"):
    image = Image.open(image_path)
    text = pytesseract.image_to_string(image, lang="eng").strip()
    return clean_number_plate(text)

def handle_plate_entry(detected_plate):
    uid = get_waiting_uid()
    if uid:
        ref = db.reference(f"ParkingSystem/RFID/{uid}")
        ref.update({
            "number_plate": detected_plate,
            "waiting_plate": False,
            "status": 0,
            "date_in": datetime.datetime.now().strftime("%Y/%m/%d %H:%M:%S")
        })
        print(f"✅ Gán biển số {detected_plate} cho UID {uid} (Xe vào)")
        log_to_firebase(uid, f"✅ Gán biển số {detected_plate} cho UID {uid} (Xe vào)")
    else:
        print("⚠️ Không có UID nào đang chờ vào!")
        log_to_firebase("unknown", "⚠️ Không có UID nào đang chờ vào!")

def handle_plate_exit(detected_plate):
    uid, stored_plate = get_confirm_uid()
    if uid:
        print(f"🆚 So sánh biển số: {detected_plate} với {stored_plate}")
        log_to_firebase(uid, f"🆚 So sánh biển số: {detected_plate} với {stored_plate}")

        ref = db.reference(f"ParkingSystem/RFID/{uid}")

        if detected_plate == stored_plate:
            ref.update({
                "status": 1,
                "confirm_plate": False,
                "date_out": datetime.datetime.now().strftime("%Y/%m/%d %H:%M:%S")
            })

            # 🔥 GỬI TÍN HIỆU MỞ CỔNG
            gate_ref = db.reference("Gate")
            gate_ref.update({
                "exit_open": True
            })

            print("✅ Biển số trùng khớp! Cho phép mở cổng (Xe ra)")
            log_to_firebase(uid, "✅ Biển số trùng khớp! Cho phép mở cổng (Xe ra)")

        else:
            print("❌ Biển số không khớp! Không cho mở cổng.")
            log_to_firebase(uid, "❌ Biển số không khớp! Không cho mở cổng.")

    else:
        print("⚠️ Không có UID nào đang chờ xác nhận ra!")
        log_to_firebase("unknown", "⚠️ Không có UID nào đang chờ xác nhận ra!")

# === Mở camera và xử lý biển số ===
cam = cv2.VideoCapture(0)
plate_cascade = cv2.CascadeClassifier("haarcascade_russian_plate_number.xml")

while True:
    ret, frame = cam.read()
    frame_gray = cv2.cvtColor(frame, cv2.COLOR_BGR2GRAY)

    plates = plate_cascade.detectMultiScale(frame_gray, scaleFactor=1.05, minNeighbors=3)

    for (x, y, w, h) in plates:
        cv2.rectangle(frame, (x, y), (x + w, y + h), (0, 255, 255), 2)
        plate_img = frame[y:y + h, x:x + w]
        gray_plate = cv2.cvtColor(plate_img, cv2.COLOR_BGR2GRAY)

        cv2.imshow("Biển số xe", gray_plate)

        if cv2.waitKey(1) == ord('s'):
            cv2.imwrite("images/numberplate.jpg", gray_plate)
            print("📷 Đã chụp ảnh biển số. Đang xử lý OCR...")
            log_to_firebase("unknown", "📷 Đã chụp ảnh biển số. Đang xử lý OCR...")

            plate = read_number_plate_from_image()
            if plate:
                print("🔍 Biển số phát hiện:", plate)
                log_to_firebase("unknown", f"🔍 Biển số phát hiện: {plate}")

                uid, stored_plate = get_confirm_uid()
                if uid:
                    handle_plate_exit(plate)
                else:
                    handle_plate_entry(plate)

            else:
                print("❌ Không nhận diện được biển số!")
                log_to_firebase("unknown", "❌ Không nhận diện được biển số!")

    if cv2.waitKey(1) == ord('q'):
        break

    cv2.imshow("Camera", frame)

cam.release()
cv2.destroyAllWindows()