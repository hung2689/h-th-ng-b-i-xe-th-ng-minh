#include <WiFi.h>
#include <Firebase_ESP_Client.h>
#include <SPI.h>
#include <MFRC522.h>
#include <ESP32Servo.h>
#include <NTPClient.h>
#include <WiFiUdp.h>
#include <TimeLib.h>

// ================= WIFI =================
#define WIFI_SSID "luan"
#define WIFI_PASSWORD "123456789"

// ================= FIREBASE =================
#define API_KEY "AIzaSyBwjHol21xFk2cM-kpcaT2mk1Cy62Ys1mw"
#define DATABASE_URL "https://biensoxe-86764-default-rtdb.firebaseio.com/"

// ================= RFID =================
#define SS_PIN 5
#define RST_PIN 4

// ================= SENSOR =================
#define MQ2_A0     36      // ĐỔI LẠI CHÂN A0 (GPIO36) cho cảm biến MQ2 - Đọc giá trị analog
#define MQ2_DO     25      // Digital output vẫn giữ nguyên nếu cần
#define FLAME_PIN  27
#define IR1        34
#define IR2        35
#define LDR_PIN    26
#define WATER_SENSOR_PIN 39  // Cảm biến mực nước (chân signal) - ADC1_CH3

// ================= NGƯỠNG CẢM BIẾN GAS =================
#define GAS_THRESHOLD 2750  // Ngưỡng phát hiện gas: dưới 2750 là bình thường, trên là có gas

// ================= OUTPUT =================
#define LED_RED     14      // cảnh báo
#define LED_YELLOW  12      // đèn trời tối
#define LED_GREEN   16      // báo cổng mở
#define BUZZER      13
#define SERVO_PIN   33

// ================= NÚT NHẤN =================
#define BUTTON_PIN 15   // Nút nhấn mở cổng thủ công

Servo servo;
MFRC522 mfrc522(SS_PIN, RST_PIN);

FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

WiFiUDP udp;
NTPClient timeClient(udp, "pool.ntp.org", 7 * 3600, 60000); // UTC+7

bool gateBusy = false;
unsigned long lastSensorRead = 0;
const unsigned long sensorInterval = 500;
unsigned long lastHeartbeat = 0;
const unsigned long heartbeatInterval = 5000;

// ================= BIẾN CHO CẢM BIẾN MỰC NƯỚC =================
int waterLevel = 0;
int waterPercentage = 0;
unsigned long lastWaterRead = 0;
const unsigned long waterInterval = 1000; // Đọc cảm biến nước mỗi 1 giây

// ================= BIẾN CHO NÚT NHẤN =================
volatile bool buttonPressed = false;  // Biến cờ dùng cho ngắt
unsigned long lastButtonPress = 0;
const unsigned long debounceDelay = 50;  // Giảm thời gian debounce còn 50ms

// ================= BIẾN CHO CẢM BIẾN GAS ANALOG =================
int gasValue = 0;           // Giá trị analog đọc từ cảm biến MQ2
bool gasDetected = false;   // Trạng thái phát hiện gas

// ================= TIME FORMAT =================
String getFormattedDate() {
  timeClient.update();
  unsigned long epochTime = timeClient.getEpochTime();
  setTime(epochTime);

  String formatted = String(year()) + "-" 
                   + (month()<10?"0":"") + String(month()) + "-" 
                   + (day()<10?"0":"") + String(day()) + " ";
  formatted += (hour()<10?"0":"") + String(hour()) + ":"
            + (minute()<10?"0":"") + String(minute()) + ":"
            + (second()<10?"0":"") + String(second());
  return formatted;
}

// ================= HÀM NGẮT CHO NÚT NHẤN =================
void IRAM_ATTR handleButtonPress() {
  // Chỉ set cờ, không làm gì phức tạp trong ngắt
  buttonPressed = true;
}

// ================= LOG =================
void logToFirebase(String uid, String message) {
  String path = "/Logs/" + String(millis());
  FirebaseJson json;
  json.set("timestamp", getFormattedDate());
  json.set("uid", uid);
  json.set("message", message);
  
  if (Firebase.RTDB.setJSON(&fbdo, path, &json)) {
    Serial.println("✅ Đã ghi log");
  } else {
    Serial.println("❌ Lỗi ghi log: " + fbdo.errorReason());
  }
}

// ================= UPDATE WARNINGS =================
void updateWarnings(bool flame, bool gas, bool light) {
  FirebaseJson warningJson;
  warningJson.set("flame", flame);
  warningJson.set("gas", gas);
  warningJson.set("gas_value", gasValue);  // Thêm giá trị gas analog
  warningJson.set("light", light);
  warningJson.set("timestamp", getFormattedDate());
  
  Firebase.RTDB.setJSON(&fbdo, "/Warnings", &warningJson);
}

// ================= UPDATE WATER LEVEL =================
void updateWaterLevel() {
  // Đọc giá trị analog từ cảm biến mực nước (0-4095)
  waterLevel = analogRead(WATER_SENSOR_PIN);
  
  // Chuyển đổi thành phần trăm (0-100%)
  // Giá trị 0 = khô, 4095 = ngập hoàn toàn trong nước
  waterPercentage = map(waterLevel, 0, 4095, 0, 100);
  
  // Giới hạn trong khoảng 0-100
  waterPercentage = constrain(waterPercentage, 0, 100);
  
  FirebaseJson waterJson;
  waterJson.set("level", waterLevel);
  waterJson.set("percentage", waterPercentage);
  waterJson.set("status", getWaterStatus(waterPercentage));
  waterJson.set("timestamp", getFormattedDate());
  
  Firebase.RTDB.setJSON(&fbdo, "/WaterSensor", &waterJson);
  
  // Log nếu mực nước thay đổi đáng kể hoặc ở mức cảnh báo
  static int lastPercentage = 0;
  static unsigned long lastWaterLog = 0;
  
  if (abs(waterPercentage - lastPercentage) >= 10 || 
      (waterPercentage > 80 && millis() - lastWaterLog > 60000)) {
    
    if (waterPercentage > 80) {
      logToFirebase("WATER", "⚠️ CẢNH BÁO: Mực nước cao (" + String(waterPercentage) + "%)");
    } else if (waterPercentage < 20 && waterPercentage > 0) {
      logToFirebase("WATER", "💧 CẢNH BÁO: Mực nước thấp (" + String(waterPercentage) + "%)");
    } else {
      logToFirebase("WATER", "💧 Mực nước: " + String(waterPercentage) + "%");
    }
    
    lastWaterLog = millis();
    lastPercentage = waterPercentage;
  }
  
  Serial.print("💧 Mực nước: ");
  Serial.print(waterLevel);
  Serial.print(" (");
  Serial.print(waterPercentage);
  Serial.println("%)");
}

// ================= GET WATER STATUS =================
String getWaterStatus(int percentage) {
  if (percentage > 80) return "critical_high";
  else if (percentage > 60) return "high";
  else if (percentage > 40) return "normal";
  else if (percentage > 20) return "low";
  else if (percentage > 0) return "critical_low";
  else return "dry";
}

// ================= UPDATE GATE STATUS =================
void updateGateStatus(String status) {
  FirebaseJson gateJson;
  gateJson.set("status", status);
  gateJson.set("timestamp", getFormattedDate());
  gateJson.set("last_action", millis());
  
  Firebase.RTDB.setJSON(&fbdo, "/Gate/status", &gateJson);
}

// ================= OPEN GATE =================
void openGate(String uid) {
  if (gateBusy) return;
  gateBusy = true;

  digitalWrite(LED_GREEN, HIGH);
  digitalWrite(LED_RED, LOW);
  Serial.println("🔓 Đang mở cổng...");
  
  updateGateStatus("opening");
  logToFirebase(uid, "🔓 Cổng đang mở");

  // Mở cổng nhanh hơn bằng cách tăng tốc độ servo
  for (int angle = 0; angle <= 90; angle++) {
    servo.write(angle);
    delay(5);  // Giảm delay từ 10ms xuống 5ms
  }

  Serial.println("🔓 Cổng đã mở");
  updateGateStatus("open");
  logToFirebase(uid, "🔓 Cổng đã mở");

  // Giảm thời gian chờ khi mở cổng
  delay(2000);  // Giảm từ 3000ms xuống 2000ms

  // Đóng cổng nhanh hơn
  for (int angle = 90; angle >= 0; angle--) {
    servo.write(angle);
    delay(5);  // Giảm delay từ 10ms xuống 5ms
  }

  digitalWrite(LED_GREEN, LOW);
  digitalWrite(LED_RED, HIGH);
  Serial.println("🔒 Cổng đã đóng");
  updateGateStatus("closed");
  logToFirebase(uid, "🔒 Cổng đã đóng");

  gateBusy = false;
}

// ================= XỬ LÝ NÚT NHẤN =================
void processButtonPress() {
  if (buttonPressed) {
    buttonPressed = false;  // Reset cờ
    
    // Kiểm tra debounce
    if (millis() - lastButtonPress > debounceDelay) {
      Serial.println("\n🔘 NÚT NHẤN ĐƯỢC NHẤN - Mở cổng thủ công NGAY LẬP TỨC");
      
      if (!gateBusy) {
        // Ghi log nhưng không để ảnh hưởng đến tốc độ mở cổng
        logToFirebase("BUTTON", "🔘 Mở cổng bằng nút nhấn thủ công");
        
        // Mở cổng NGAY LẬP TỨC
        openGate("MANUAL_BUTTON");
      } else {
        Serial.println("⚠️ Cổng đang bận, không thể mở bằng nút nhấn");
        logToFirebase("BUTTON", "⚠️ Thử mở cổng nhưng cổng đang bận");
        
        // Báo hiệu cổng đang bận bằng LED đỏ nhấp nháy
        for (int i = 0; i < 3; i++) {
          digitalWrite(LED_RED, HIGH);
          delay(50);
          digitalWrite(LED_RED, LOW);
          delay(50);
        }
      }
      
      lastButtonPress = millis();
    }
  }
}

// ================= ĐỌC CẢM BIẾN GAS ANALOG =================
void readGasSensor() {
  // Đọc giá trị analog từ chân A0 (GPIO36)
  gasValue = analogRead(MQ2_A0);
  
  // Kiểm tra ngưỡng phát hiện gas
  // Theo yêu cầu: dưới 2750 là bình thường, trên 2750 là có gas
  bool newGasState = (gasValue > GAS_THRESHOLD);
  
  // In giá trị gas ra Serial
  Serial.print("🔵 Giá trị gas: ");
  Serial.print(gasValue);
  Serial.print(" (Ngưỡng: ");
  Serial.print(GAS_THRESHOLD);
  Serial.print(") - ");
  
  if (newGasState) {
    Serial.println("⚠️ PHÁT HIỆN GAS!");
  } else {
    Serial.println("✅ Bình thường");
  }
  
  // Cập nhật trạng thái gas nếu có thay đổi
  if (newGasState != gasDetected) {
    gasDetected = newGasState;
    
    if (gasDetected) {
      Serial.println("⚠️ CẢNH BÁO: Phát hiện gas (vượt ngưỡng 2750)!");
    } else {
      Serial.println("✅ Gas trở lại bình thường (dưới ngưỡng 2750)");
    }
  }
  
  // Gửi giá trị gas lên Firebase
  FirebaseJson gasJson;
  gasJson.set("value", gasValue);
  gasJson.set("threshold", GAS_THRESHOLD);
  gasJson.set("detected", gasDetected);
  gasJson.set("timestamp", getFormattedDate());
  
  Firebase.RTDB.setJSON(&fbdo, "/GasSensor", &gasJson);
}

// ================= FIRE ALERT =================
void fireAlert() {
  Serial.println("🔥 CO LUA! - Kích hoạt cảnh báo");
  
  digitalWrite(LED_RED, HIGH);
  digitalWrite(BUZZER, HIGH);
  servo.write(90);
  
  updateWarnings(true, gasDetected, digitalRead(LDR_PIN) == HIGH);
  
  static unsigned long lastFireLog = 0;
  if (millis() - lastFireLog > 5000) {
    logToFirebase("SYSTEM", "🔥 CẢNH BÁO: Phát hiện lửa!");
    lastFireLog = millis();
  }
}

// ================= GAS ALERT =================
void gasAlert() {
  Serial.println("⚠️ CO GAS! - Kích hoạt cảnh báo");
  
  digitalWrite(LED_RED, HIGH);
  digitalWrite(BUZZER, HIGH);
  
  updateWarnings(digitalRead(FLAME_PIN) == LOW, true, digitalRead(LDR_PIN) == HIGH);
  
  static unsigned long lastGasLog = 0;
  if (millis() - lastGasLog > 5000) {
    logToFirebase("SYSTEM", "⚠️ CẢNH BÁO: Phát hiện gas (giá trị: " + String(gasValue) + " > 2750)!");
    lastGasLog = millis();
  }
}

// ================= READ SENSORS =================
void readSensors() {
  static int lastFlameState = HIGH;
  static int lastGasState = HIGH;
  static int lastLightState = LOW;
  
  // Đọc cảm biến gas analog trước
  readGasSensor();
  
  int flameState = digitalRead(FLAME_PIN);
  int slot1 = digitalRead(IR1);
  int slot2 = digitalRead(IR2);
  int lightState = digitalRead(LDR_PIN);

  Serial.println("\n======= TRẠNG THÁI HỆ THỐNG =======");

  // XỬ LÝ CẢNH BÁO
  if (flameState == LOW) {
    fireAlert();
  } else if (gasDetected) {  // Sử dụng gasDetected thay vì digitalRead
    gasAlert();
  } else {
    digitalWrite(LED_RED, LOW);
    digitalWrite(BUZZER, LOW);
    if (!gateBusy) servo.write(0);
    
    if (lastFlameState != flameState || lastGasState != gasDetected || lastLightState != lightState) {
      updateWarnings(false, false, lightState == HIGH);
    }
  }

  // CẢM BIẾN ÁNH SÁNG
  if (lightState == HIGH) {
    Serial.println("🌚 Trời tối - Bật đèn vàng");
    digitalWrite(LED_YELLOW, HIGH);
  } else {
    Serial.println("🌞 Trời sáng - Tắt đèn vàng");
    digitalWrite(LED_YELLOW, LOW);
  }

  // CẢM BIẾN BÃI ĐỖ XE
  Serial.print("🚗 Slot 1: ");
  Serial.print(slot1 == LOW ? "Có xe" : "Trống");
  Serial.print(" | Slot 2: ");
  Serial.println(slot2 == LOW ? "Có xe" : "Trống");

  FirebaseJson parkingJson;
  parkingJson.set("slot1", slot1 == LOW ? "occupied" : "empty");
  parkingJson.set("slot2", slot2 == LOW ? "occupied" : "empty");
  parkingJson.set("timestamp", getFormattedDate());
  
  Firebase.RTDB.setJSON(&fbdo, "/Parking/status", &parkingJson);

  lastFlameState = flameState;
  lastGasState = gasDetected;
  lastLightState = lightState;

  Serial.println("===================================\n");
}

// ================= SEND HEARTBEAT =================
void sendHeartbeat() {
  FirebaseJson heartbeatJson;
  heartbeatJson.set("last_seen", getFormattedDate());
  heartbeatJson.set("timestamp", millis());
  heartbeatJson.set("rssi", WiFi.RSSI());
  heartbeatJson.set("ip", WiFi.localIP().toString());
  
  Firebase.RTDB.setJSON(&fbdo, "/System/ESP32/heartbeat", &heartbeatJson);
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);
  delay(1000);
  
  Serial.println("\n=== KHỞI ĐỘNG HỆ THỐNG ===");

  // Cấu hình chân INPUT
  pinMode(MQ2_A0, INPUT);      // Chân analog A0 cho MQ2
  pinMode(MQ2_DO, INPUT);      // Vẫn giữ digital output nếu cần
  pinMode(FLAME_PIN, INPUT);
  pinMode(IR1, INPUT);
  pinMode(IR2, INPUT);
  pinMode(LDR_PIN, INPUT);
  pinMode(WATER_SENSOR_PIN, INPUT); // Cảm biến mực nước
  
  // Cấu hình nút nhấn với ngắt
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(BUTTON_PIN), handleButtonPress, FALLING);

  // Cấu hình chân OUTPUT
  pinMode(LED_RED, OUTPUT);
  pinMode(LED_YELLOW, OUTPUT);
  pinMode(LED_GREEN, OUTPUT);
  pinMode(BUZZER, OUTPUT);

  // Tắt tất cả đèn và còi
  digitalWrite(LED_RED, LOW);
  digitalWrite(LED_YELLOW, LOW);
  digitalWrite(LED_GREEN, LOW);
  digitalWrite(BUZZER, HIGH);
  delay(100);
  digitalWrite(BUZZER, LOW);

  // Khởi tạo Servo
  servo.attach(SERVO_PIN);
  servo.write(0);
  Serial.println("✅ Servo sẵn sàng");

  Serial.println("✅ Nút nhấn D15 sẵn sàng (phản hồi ngay lập tức)");

  // Kết nối WiFi
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Đang kết nối WiFi");
  
  int wifiTimeout = 0;
  while (WiFi.status() != WL_CONNECTED && wifiTimeout < 40) { // Tăng thời gian chờ lên 20 giây (40 * 500ms)
    Serial.print(".");
    delay(500);
    wifiTimeout++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✅ WiFi đã kết nối");
    Serial.print("IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\n❌ Không thể kết nối WiFi");
  }

  // FIREBASE SETUP
  config.api_key = API_KEY;
  config.database_url = DATABASE_URL;

  if (Firebase.signUp(&config, &auth, "", "")) {
    Serial.println("✅ Anonymous SignUp OK");
  } else {
    Serial.printf("❌ SignUp failed: %s\n", config.signer.signupError.message.c_str());
  }

  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);

  if (Firebase.ready()) {
    Serial.println("🔥 Firebase READY");
  } else {
    Serial.println("❌ Firebase NOT READY");
  }

  // Khởi tạo RFID
  SPI.begin();
  mfrc522.PCD_Init();
  Serial.println("✅ RFID sẵn sàng");

  // Khởi tạo NTP
  timeClient.begin();
  timeClient.update();
  Serial.println("✅ NTP sẵn sàng");

  Serial.println("\n=== CẢM BIẾN GAS ===");
  Serial.println("🔵 Chân A0 (GPIO36) - Đọc giá trị analog");
  Serial.println("📊 Ngưỡng phát hiện: 2750");
  Serial.println("   - Dưới 2750: Bình thường");
  Serial.println("   - Trên 2750: Có gas");
  
  Serial.println("\n=== HỆ THỐNG SẴN SÀNG ===\n");
  
  logToFirebase("SYSTEM", "🚀 Hệ thống khởi động - Cảm biến gas A0, ngưỡng 2750");
  updateGateStatus("closed");
  sendHeartbeat();
}

// ================= LOOP =================
void loop() {
  timeClient.update();
  
  // XỬ LÝ NÚT NHẤN - ƯU TIÊN CAO NHẤT
  processButtonPress();
  
  // Đọc cảm biến theo khoảng thời gian
  if (millis() - lastSensorRead >= sensorInterval) {
    readSensors();
    lastSensorRead = millis();
  }
  
  // Đọc cảm biến mực nước
  if (millis() - lastWaterRead >= waterInterval) {
    updateWaterLevel();
    lastWaterRead = millis();
  }
  
  // Gửi heartbeat định kỳ
  if (millis() - lastHeartbeat >= heartbeatInterval) {
    sendHeartbeat();
    lastHeartbeat = millis();
  }

  // ================= KIỂM TRA MỞ CỔNG XE RA =================
  static unsigned long lastCheckExit = 0;
  if(millis() - lastCheckExit > 2000) {  // Chỉ kiểm tra lại mỗi 2 giây
    if (Firebase.RTDB.getBool(&fbdo, "/Gate/exit_open")) {
      if (fbdo.boolData()) {
        Serial.println("🚗 Xe ra - Mở cổng do biển số khớp");

        if (!gateBusy) {
          openGate("EXIT");
        }

        // reset lại biến
        Firebase.RTDB.setBool(&fbdo, "/Gate/exit_open", false);
      }
    }
    lastCheckExit = millis();
  }

  // KIỂM TRA RFID
  if (mfrc522.PICC_IsNewCardPresent() && mfrc522.PICC_ReadCardSerial() && !gateBusy) {
    
    String UID = "";
    for (byte i = 0; i < mfrc522.uid.size; i++) {
      if (mfrc522.uid.uidByte[i] < 0x10) UID += "0";
      UID += String(mfrc522.uid.uidByte[i], HEX);
    }
    UID.toUpperCase();
    
    Serial.println("\n📱 PHÁT HIỆN THẺ RFID");
    Serial.println("UID: " + UID);
    
    String path = "/ParkingSystem/RFID/" + UID;
    
    if (Firebase.RTDB.getInt(&fbdo, path + "/status")) {
      int status = fbdo.intData();
      
      if (status == 0) {
        // Xe đang trong bãi -> chuẩn bị ra
        Firebase.RTDB.setBool(&fbdo, path + "/confirm_plate", true);
        logToFirebase(UID, "🚗 Xe chuẩn bị ra - Chờ xác nhận biển số");
        Serial.println("🚗 Xe đang trong bãi - Chờ xác nhận biển số ra");
      } else {
        // Xe mới vào
        FirebaseJson json;
        json.set("uid", UID);
        json.set("status", 0);
        json.set("waiting_plate", true);
        json.set("date_in", getFormattedDate());
        
        Firebase.RTDB.setJSON(&fbdo, path, &json);
        logToFirebase(UID, "🚗 Xe vào - Chờ nhận diện biển số");
        Serial.println("🚗 Xe mới vào - Chờ nhận diện biển số");
        
        openGate(UID);
      }
    } else {
      // Xe mới hoàn toàn
      FirebaseJson json;
      json.set("uid", UID);
      json.set("status", 0);
      json.set("waiting_plate", true);
      json.set("date_in", getFormattedDate());
      
      Firebase.RTDB.setJSON(&fbdo, path, &json);
      logToFirebase(UID, "🚗 Xe mới vào - Chờ nhận diện biển số");
      Serial.println("🚗 Xe mới vào - Chờ nhận diện biển số");
      
      openGate(UID);
    }
    
    mfrc522.PICC_HaltA();
    mfrc522.PCD_StopCrypto1();
    delay(1000);
  }
  
  delay(10);  // Giảm delay xuống 10ms để phản hồi nhanh hơn
}