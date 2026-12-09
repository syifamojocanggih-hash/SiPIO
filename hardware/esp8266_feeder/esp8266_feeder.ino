/**
 * SiPIO - Sistem Pemantau Ikan Otomatis (IoT)
 * Node: ESP8266 Smart Fish Feeder & Pond Telemetry
 * 
 * Fitur Utama:
 * 1. Sensor Suhu Air Kolam Digital DS18B20 (DallasTemperature)
 * 2. Sensor Pelampung Air (Float Switch Interlock Safety Protection)
 * 3. Penggerak Pakan Motor Servo Pelet Otomatis & Manual
 * 4. Komunikasi Broker MQTT Bi-directional (Pub/Sub)
 * 5. Penyimpanan Jadwal Pakan Offline Berbasis LittleFS Flash Memory
 * 6. Sinkronisasi Jam Real-Time Berbasis NTP (Network Time Protocol)
 */

#if defined(ESP8266)
  #include <ESP8266WiFi.h>
  #include <ESP8266WebServer.h>
  #include <Servo.h>
#elif defined(ESP32)
  #include <WiFi.h>
#else
  #include <WiFi.h>
  #include <Servo.h>
#endif
#include <PubSubClient.h>
#include <WiFiUdp.h>
#include <ArduinoJson.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <LittleFS.h>
#include <time.h>

// Muat konfigurasi (jika config.h belum ada, gunakan config.h.example)
#if __has_include("config.h")
  #include "config.h"
#else
  #include "config.h.example"
#endif

#ifndef SERVO_ANGLE_CLOSED
  #define SERVO_ANGLE_CLOSED 90
#endif
#ifndef SERVO_ANGLE_OPEN
  #define SERVO_ANGLE_OPEN 65
#endif
#ifndef IR_DETECT_DISTANCE_MM
  #define IR_DETECT_DISTANCE_MM 65
#endif

#if defined(ESP32)
// Wrapper PWM Servo 50Hz berbasis LEDC bawaan ESP32 Core 3.x (tanpa bentrok library Servo AVR)
class SiPIOEsp32Servo {
  int _pin = -1;
public:
  void attach(int pin) {
    _pin = pin;
    ledcAttach(_pin, 50, 14);
  }
  void write(int angle) {
    if (_pin < 0) return;
    int clamped = constrain(angle, 0, 180);
    uint32_t pulseUs = 500 + ((uint32_t)clamped * 1900) / 180;
    uint32_t duty = (pulseUs * 16383UL) / 20000UL;
    ledcWrite(_pin, duty);
  }
  void detach() {
    if (_pin >= 0) {
      ledcDetach(_pin);
      _pin = -1;
    }
  }
};
#endif

// -------------------------------------------------------------
// Deklarasi Objek Perangkat Keras
// -------------------------------------------------------------
OneWire oneWire(PIN_DS18B20);
DallasTemperature tempSensor(&oneWire);
#if defined(ESP32)
SiPIOEsp32Servo feederServo;
#else
Servo feederServo;
#endif
WiFiClient espWifiClient;
PubSubClient mqttClient(espWifiClient);
WiFiUDP sipioUdp;
char runtimeMqttServer[40] = "";
bool udpDiscoveryStarted = false;
unsigned long lastDiscoverSendMillis = 0;
#if defined(ESP8266)
ESP8266WebServer localWebServer(80);
#endif

// -------------------------------------------------------------
// Struktur Data Jadwal Pakan (Maksimal 10 Jadwal)
// -------------------------------------------------------------
struct FeedSchedule {
  int id;
  char timeStr[6]; // Format "HH:MM"
  int durationMs;
  bool enabled;
};

#define MAX_SCHEDULES 10
FeedSchedule schedules[MAX_SCHEDULES];
int totalSchedules = 0;

// -------------------------------------------------------------
// Variabel State, Timer & Ambang Pengaman (PRD Section 6.1 F-07 & F-09)
// -------------------------------------------------------------
unsigned long lastTelemetryMillis = 0;
unsigned long lastMqttRetryMillis = 0;
unsigned long lastWifiRetryMillis = 0;
int lastFeedMinute = -1;
float lastTemperature = 0.0;
bool hasValidTemperature = false;
bool lastLevelOk = true;
bool lastFeedStockOk = true;

// Ambang Pengaman Lokal
float thresholdTempMin = DEFAULT_TEMP_MIN;
float thresholdTempMax = DEFAULT_TEMP_MAX;
unsigned long minGapMinutes = DEFAULT_MIN_GAP_MIN;
unsigned long lastFeedSuccessMillis = 0;
bool hasFedBefore = false;

// State Debounce Tombol Hardware & Antrean Log Offline
#if defined(ESP32)
  #define SIPIO_ISR_ATTR IRAM_ATTR
#else
  #define SIPIO_ISR_ATTR ICACHE_RAM_ATTR
#endif
unsigned long lastButtonTriggerMillis = 0;
bool prevExtButtonPressed = false;
unsigned long extButtonDownSince = 0;
volatile bool extButtonIrqLatched = false;
bool prevBootButtonPressed = false;
unsigned long bootButtonDownSince = 0;

void SIPIO_ISR_ATTR onExtButtonPress() {
  extButtonIrqLatched = true;
}

struct PendingFeedLog {
  bool isSkip;
  char payload[256];
};
#define MAX_PENDING_LOGS 8
PendingFeedLog pendingLogs[MAX_PENDING_LOGS];
int pendingLogCount = 0;

// -------------------------------------------------------------
// Prototipe Fungsi
// -------------------------------------------------------------
void setupWiFi();
void connectMQTT();
void mqttCallback(char* topic, byte* payload, unsigned int length);
void loadSchedulesFromFS();
void saveSchedulesToFS(const char* jsonString);
bool isWaterLevelSafe();
bool isFeedStockAvailable();
void publishOrQueueFeedEvent(bool isSkip, const char* jsonPayload);
void flushPendingFeedEvents();
void checkSipioServerDiscovery();
void checkHardwareButton();
void executeFeeding(int durationMs, const char* source);
void sendTelemetry();
void checkScheduledFeeding();

// =============================================================
// SETUP
// =============================================================
void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println();
  Serial.println(F("=========================================="));
  Serial.println(F("   SiPIO - ESP8266 Feeder Node Memulai   "));
#if defined(ESP8266)
  Serial.printf("   Reset reason: %s\n", ESP.getResetReason().c_str());
#endif
  Serial.println(F("=========================================="));

  // Inisialisasi Sensor Suhu DS18B20 (cek pin utama & scan pin lain bila tidak terdeteksi)
  tempSensor.begin();
  tempSensor.setResolution(11); // 11-bit resolusi (0.125°C presisi, ~375ms konversi)
  int dsCount = tempSensor.getDeviceCount();
  if (dsCount > 0) {
    Serial.printf("[DS18B20] Terdeteksi %d sensor suhu air pada GPIO%d.\n", dsCount, PIN_DS18B20);
  } else {
    Serial.printf("[DS18B20] PERINGATAN: Sensor tidak terdeteksi pada GPIO%d! Memindai pin lain...\n", PIN_DS18B20);
#if defined(ESP32)
    const int scanPins[] = {2, 12, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33};
    const int scanCount = 17;
#else
    const int scanPins[] = {2, 12, 13, 14, 15};
    const int scanCount = 5;
#endif
    bool foundElsewhere = false;
    for (int i = 0; i < scanCount; i++) {
      int candidate = scanPins[i];
      if (candidate == PIN_DS18B20) continue;
      OneWire probeBus(candidate);
      uint8_t probeAddr[8];
      if (probeBus.search(probeAddr)) {
        Serial.printf("[DS18B20 SCAN] DITEMUKAN sensor DS18B20 di GPIO%d! Ubah PIN_DS18B20 di config.h ke %d atau pindahkan kabel ke GPIO%d.\n",
                      candidate, candidate, PIN_DS18B20);
        foundElsewhere = true;
      }
    }
    if (!foundElsewhere) {
      Serial.println(F("[DS18B20 SCAN] Tidak ada sensor ditemukan di pin mana pun -> cek kabel DATA/VCC(3.3V)/GND & resistor pull-up 4.7k ohm."));
    }
  }

  // Inisialisasi Pin (interrupt & servo dipasang setelah WiFi agar lonjakan arus boot tidak bentrok)
  pinMode(PIN_FLOAT_SWITCH, INPUT_PULLUP);
  pinMode(PIN_IR_FEED, IR_FEED_ACTIVE_LOW ? INPUT_PULLUP : INPUT);
  pinMode(PIN_FEED_BUTTON, BUTTON_ACTIVE_LOW ? INPUT_PULLUP : INPUT);
#if USE_BUILTIN_BOOT_BTN
  pinMode(PIN_BUILTIN_BUTTON, INPUT_PULLUP);
#endif
  pinMode(PIN_LED_STATUS, OUTPUT);
  digitalWrite(PIN_LED_STATUS, HIGH); // LED Builtin ESP8266 Active Low
  Serial.printf("[IR FEED] Sensor pakan FC-51 aktif di GPIO%d (D6), ambang jarak <= %dmm.\n",
                PIN_IR_FEED, IR_DETECT_DISTANCE_MM);
  Serial.printf("[BUTTON] Tombol hardware pakan manual aktif di GPIO%d / D7 (dan FLASH/BOOT GPIO%d).\n",
                PIN_FEED_BUTTON, PIN_BUILTIN_BUTTON);
  int initBtnRaw = digitalRead(PIN_FEED_BUTTON);
  if ((BUTTON_ACTIVE_LOW && initBtnRaw == LOW) || (!BUTTON_ACTIVE_LOW && initBtnRaw == HIGH)) {
    Serial.printf("[BUTTON] PERINGATAN: GPIO%d (D7) sudah aktif saat boot! Cek posisi kaki tactile switch (kemungkinan short terus).\n",
                  PIN_FEED_BUTTON);
  } else {
    Serial.printf("[BUTTON] Status awal GPIO%d (D7) = %s (normal, siap ditekan ke GND).\n",
                  PIN_FEED_BUTTON, initBtnRaw == HIGH ? "HIGH" : "LOW");
  }

  // Inisialisasi LittleFS Flash Storage
#if defined(ESP32)
  if (LittleFS.begin(true)) {
#else
  if (LittleFS.begin()) {
#endif
    Serial.println(F("[LittleFS] Sistem berkas flash berhasil dimuat."));
    loadSchedulesFromFS();
  } else {
    Serial.println(F("[LittleFS] PERINGATAN: Gagal memuat LittleFS. Memformat..."));
    LittleFS.format();
    LittleFS.begin();
  }

  // Koneksi WiFi
  setupWiFi();

  // Konfigurasi Sinkronisasi Waktu NTP (UTC+7 WIB) hanya jika WiFi sudah terhubung
  configTime(TIMEZONE_OFFSET_HOURS * 3600, 0, NTP_SERVER_PRIMARY, NTP_SERVER_BACKUP);
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println(F("[NTP] Menunggu sinkronisasi waktu jaringan..."));
    time_t now = time(nullptr);
    int ntpRetry = 0;
    while (now < 8 * 3600 * 2 && ntpRetry < 10) {
      delay(500);
      Serial.print(F("."));
      now = time(nullptr);
      ntpRetry++;
    }
    Serial.println();
    struct tm timeinfo;
    gmtime_r(&now, &timeinfo);
    Serial.printf("[NTP] Waktu terkini: %02d:%02d:%02d\n", (timeinfo.tm_hour + TIMEZONE_OFFSET_HOURS) % 24, timeinfo.tm_min, timeinfo.tm_sec);
  } else {
    Serial.println(F("[NTP] WiFi belum terhubung, sinkronisasi waktu ditunda."));
  }

  // Konfigurasi Broker MQTT (awal pakai config.h, otomatis diperbarui via UDP beacon bila IP hotspot berubah)
  strlcpy(runtimeMqttServer, MQTT_SERVER, sizeof(runtimeMqttServer));
  mqttClient.setServer(runtimeMqttServer, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  mqttClient.setBufferSize(1024); // Alokasi buffer untuk array jadwal pakan
  mqttClient.setSocketTimeout(2); // Batasi timeout koneksi MQTT ke 2 detik agar loop & tombol tetap responsif
  if (WiFi.status() == WL_CONNECTED) {
    sipioUdp.begin(8889);
    udpDiscoveryStarted = true;
  }

#if defined(ESP8266)
  localWebServer.on("/", []() {
    String html = F("<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                    "<title>SiPIO NodeMCU Feeder</title><style>body{font-family:sans-serif;text-align:center;margin-top:40px;background:#f2f2f2}"
                    "button{background:#0284c7;color:#fff;border:none;padding:16px 32px;font-size:18px;border-radius:10px;cursor:pointer}</style></head>"
                    "<body><h2>SiPIO Feeder NodeMCU</h2><button onclick=\"fetch('/feed').then(r=>r.text()).then(t=>document.getElementById('s').innerText=t)\">"
                    "Beri Pakan Sekarang</button><p id='s'>Siap</p></body></html>");
    localWebServer.send(200, "text/html", html);
  });
  localWebServer.on("/feed", []() {
    if (!isWaterLevelSafe()) {
      localWebServer.send(200, "text/plain", "DITAHAN Safety Interlock: Level air kolam rendah (Float Switch D5 terbuka).");
      return;
    }
    executeFeeding(DEFAULT_FEED_MS, "Manual (Web Lokal NodeMCU)");
    localWebServer.send(200, "text/plain", "OK: Pakan berhasil diberikan melalui servo D1!");
  });
  localWebServer.begin();
  Serial.println(F("[HTTP LOKAL] Web test feeder aktif di port 80 (/feed)."));
#endif

  // Pasang servo & interrupt tombol SETELAH WiFi siap agar lonjakan arus WiFi + Servo tidak bikin brownout saat boot
  feederServo.attach(PIN_SERVO);
  feederServo.write(SERVO_ANGLE_CLOSED);
  delay(300);
  Serial.printf("[SERVO] Inisialisasi awal posisi %d deg pada GPIO%d (D1) selesai.\n", SERVO_ANGLE_CLOSED, PIN_SERVO);
  attachInterrupt(digitalPinToInterrupt(PIN_FEED_BUTTON), onExtButtonPress, BUTTON_ACTIVE_LOW ? FALLING : RISING);
}

// =============================================================
// MAIN LOOP
// =============================================================
void loop() {
#if defined(ESP8266)
  localWebServer.handleClient();
#endif
  // 1. Pemeliharaan Koneksi WiFi, Auto-Discovery IP Server & MQTT
  if (WiFi.status() == WL_CONNECTED) {
    checkSipioServerDiscovery();
    if (!mqttClient.connected()) {
      unsigned long currentMillis = millis();
      if (currentMillis - lastMqttRetryMillis > 5000) {
        lastMqttRetryMillis = currentMillis;
        connectMQTT();
      }
    } else {
      mqttClient.loop();
    }
  } else {
    udpDiscoveryStarted = false;
    // Auto-reconnect WiFi setiap 15 detik jika terputus
    unsigned long currentMillis = millis();
    if (currentMillis - lastWifiRetryMillis > 15000) {
      lastWifiRetryMillis = currentMillis;
      Serial.println(F("[WiFi] Terputus. Mencoba menghubungkan kembali..."));
#if defined(ESP32)
      WiFi.reconnect();
#else
      WiFi.disconnect(false);
      WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
#endif
      
      // Tunggu singkat (3 detik) agar tidak memblokir loop terlalu lama
      int retries = 0;
      while (WiFi.status() != WL_CONNECTED && retries < 6) {
        delay(500);
        retries++;
      }
      
      if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("[WiFi] Berhasil terhubung kembali! IP: %s | RSSI: %d dBm\n",
                      WiFi.localIP().toString().c_str(), WiFi.RSSI());
      } else {
        Serial.println(F("[WiFi] Masih gagal. Akan dicoba lagi dalam 15 detik."));
      }
    }
  }

  // 2. Cek Tombol Fisik Hardware Pakan Manual (berfungsi baik online maupun offline)
  checkHardwareButton();

  // 3. Publikasi Telemetri Periodik
  unsigned long nowMillis = millis();
  if (nowMillis - lastTelemetryMillis >= TELEMETRY_INTERVAL_MS) {
    lastTelemetryMillis = nowMillis;
    sendTelemetry();
  }

  // 4. Pengecekan Jadwal Pakan Otomatis (Offline-Capable via NTP + LittleFS)
  checkScheduledFeeding();

  delay(10);
}

// -------------------------------------------------------------
// Pengaturan & Koneksi WiFi Kolam
// -------------------------------------------------------------
void setupWiFi() {
  Serial.printf("[WiFi] Menghubungkan ke SSID: %s\n", WIFI_SSID);
  Serial.flush();
  delay(50);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 25) {
    delay(500);
    Serial.print(F("."));
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println();
    Serial.printf("[WiFi] Terhubung! Alamat IP: %s | RSSI: %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  } else {
    Serial.println();
    Serial.println(F("[WiFi] PERINGATAN: Gagal terhubung ke WiFi. Berjalan dalam mode mandiri/offline."));
  }
}

// -------------------------------------------------------------
// Koneksi ke Broker MQTT dengan LWT (Last Will & Testament)
// -------------------------------------------------------------
void connectMQTT() {
  Serial.printf("[MQTT] Menghubungi broker (%s:%d)... ", runtimeMqttServer, MQTT_PORT);

  // Konfigurasi pesan LWT: jika ESP mati tiba-tiba, broker otomatis publish "offline"
  bool connected = false;
  if (strlen(MQTT_USER) > 0) {
    connected = mqttClient.connect(MQTT_CLIENT_ID, MQTT_USER, MQTT_PASSWORD, TOPIC_STATUS, 1, true, "offline");
  } else {
    connected = mqttClient.connect(MQTT_CLIENT_ID, TOPIC_STATUS, 1, true, "offline");
  }

  if (connected) {
    Serial.println(F("BERHASIL!"));
    // Beritahukan sistem bahwa feeder sedang ONLINE
    mqttClient.publish(TOPIC_STATUS, "online", true);

    // Berlangganan topik perintah pakan, sinkronisasi jadwal, dan ambang batas
    mqttClient.subscribe(TOPIC_COMMAND, 1);
    mqttClient.subscribe(TOPIC_SCHEDULES, 1);
    mqttClient.subscribe(TOPIC_THRESHOLDS, 1);
    Serial.printf("[MQTT] Berlangganan: %s, %s, %s\n", TOPIC_COMMAND, TOPIC_SCHEDULES, TOPIC_THRESHOLDS);

    // Kirim log pakan yang sempat tertunda saat offline
    flushPendingFeedEvents();
  } else {
    Serial.printf("GAGAL (rc=%d). Akan dicoba kembali dalam 5 detik.\n", mqttClient.state());
  }
}

// -------------------------------------------------------------
// Callback Pesan Masuk dari MQTT Broker
// -------------------------------------------------------------
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  // Salin payload ke string aman
  char message[length + 1];
  memcpy(message, payload, length);
  message[length] = '\0';

  Serial.printf("[MQTT RX] Topik: %s | Pesan: %s\n", topic, message);

  // A. Perintah Pakan Cepat (Manual Feed)
  if (strcmp(topic, TOPIC_COMMAND) == 0) {
    StaticJsonDocument<256> doc;
    DeserializationError error = deserializeJson(doc, message);

    if (!error) {
      const char* action = doc["action"] | "";
      int durationMs = doc["duration_ms"] | DEFAULT_FEED_MS;

      if (strcmp(action, "feed") == 0 || (strlen(action) == 0 && doc.containsKey("duration_ms"))) {
        Serial.printf("[AKSI] Perintah pakan manual diterima: durasi %d ms\n", durationMs);
        executeFeeding(durationMs, "Manual (MQTT Remote)");
      }
    }
  }

  // B. Sinkronisasi Jadwal Pakan dari Dashboard (LittleFS Storage)
  else if (strcmp(topic, TOPIC_SCHEDULES) == 0) {
    Serial.println(F("[JADWAL] Menerima pembaruan array jadwal pakan."));
    saveSchedulesToFS(message);
    loadSchedulesFromFS();
  }

  // C. Pembaruan Ambang Pengaman Sistem (PRD Section 11 & 13.1)
  else if (strcmp(topic, TOPIC_THRESHOLDS) == 0) {
    StaticJsonDocument<256> doc;
    DeserializationError error = deserializeJson(doc, message);
    if (!error) {
      if (doc.containsKey("temp_min")) thresholdTempMin = doc["temp_min"];
      if (doc.containsKey("temp_max")) thresholdTempMax = doc["temp_max"];
      if (doc.containsKey("min_gap_min")) minGapMinutes = doc["min_gap_min"];
      Serial.printf("[AMBANG] Diperbarui: Suhu %.1f - %.1f C | Jeda: %lu menit\n",
                    thresholdTempMin, thresholdTempMax, minGapMinutes);
    }
  }
}

// -------------------------------------------------------------
// Antrean Log Pakan (Pastikan Semua Pakan Tercatat ke History Web)
// -------------------------------------------------------------
void publishOrQueueFeedEvent(bool isSkip, const char* jsonPayload) {
  const char* targetTopic = isSkip ? TOPIC_EVENT_SKIP : TOPIC_EVENT_FEED;
  if (mqttClient.connected() && mqttClient.publish(targetTopic, jsonPayload)) {
    mqttClient.loop();
    return;
  }

  if (pendingLogCount < MAX_PENDING_LOGS) {
    pendingLogs[pendingLogCount].isSkip = isSkip;
    strncpy(pendingLogs[pendingLogCount].payload, jsonPayload, sizeof(pendingLogs[pendingLogCount].payload) - 1);
    pendingLogs[pendingLogCount].payload[sizeof(pendingLogs[pendingLogCount].payload) - 1] = '\0';
    pendingLogCount++;
    Serial.printf("[LOG ANTREAN] MQTT offline, log pakan disimpan sementara (%d/%d).\n", pendingLogCount, MAX_PENDING_LOGS);
  }
}

void flushPendingFeedEvents() {
  if (!mqttClient.connected() || pendingLogCount == 0) return;
  Serial.printf("[LOG ANTREAN] Mengirim %d log pakan tertunda ke server...\n", pendingLogCount);
  int remaining = 0;
  for (int i = 0; i < pendingLogCount; i++) {
    const char* targetTopic = pendingLogs[i].isSkip ? TOPIC_EVENT_SKIP : TOPIC_EVENT_FEED;
    if (!mqttClient.publish(targetTopic, pendingLogs[i].payload)) {
      pendingLogs[remaining++] = pendingLogs[i];
    }
    delay(20);
  }
  pendingLogCount = remaining;
}

// -------------------------------------------------------------
// Auto-Discovery IP Laptop/Server SiPIO via UDP Port 8889 / 8888
// -------------------------------------------------------------
void checkSipioServerDiscovery() {
  if (!udpDiscoveryStarted) {
    sipioUdp.begin(8889);
    udpDiscoveryStarted = true;
    lastDiscoverSendMillis = 0;
  }

  unsigned long now = millis();
  if (!mqttClient.connected() && (lastDiscoverSendMillis == 0 || now - lastDiscoverSendMillis >= 3000UL)) {
    lastDiscoverSendMillis = now;
    IPAddress localIp = WiFi.localIP();
    IPAddress subnetBcast(localIp[0], localIp[1], localIp[2], 255);
    const char* probe = "SIPIO_DISCOVER";
    sipioUdp.beginPacket(subnetBcast, 8888);
    sipioUdp.write((const uint8_t*)probe, strlen(probe));
    sipioUdp.endPacket();

    IPAddress globalBcast(255, 255, 255, 255);
    sipioUdp.beginPacket(globalBcast, 8888);
    sipioUdp.write((const uint8_t*)probe, strlen(probe));
    sipioUdp.endPacket();
  }

  int packetSize = sipioUdp.parsePacket();
  if (packetSize <= 0) return;

  char pkt[256];
  int len = sipioUdp.read(pkt, sizeof(pkt) - 1);
  if (len <= 0) return;
  pkt[len] = '\0';

  if (strstr(pkt, "\"service\"") == NULL || strstr(pkt, "sipio") == NULL) {
    return;
  }

  StaticJsonDocument<256> doc;
  DeserializationError err = deserializeJson(doc, pkt);
  if (err) return;

  const char* foundIpStr = doc["ip"] | "";
  IPAddress candidate;
  if (!candidate.fromString(foundIpStr)) {
    candidate = sipioUdp.remoteIP();
  }

  IPAddress localIp = WiFi.localIP();
  if (candidate[0] != localIp[0] || candidate[1] != localIp[1]) {
    return;
  }

  String candStr = candidate.toString();
  if (strcmp(runtimeMqttServer, candStr.c_str()) != 0) {
    strlcpy(runtimeMqttServer, candStr.c_str(), sizeof(runtimeMqttServer));
    mqttClient.setServer(runtimeMqttServer, MQTT_PORT);
    lastMqttRetryMillis = 0; // Paksa konek ulang segera dengan IP baru
    Serial.printf("[AUTO-IP] Server SiPIO ditemukan otomatis di %s! Menyambungkan MQTT...\n", runtimeMqttServer);
  }
}

// -------------------------------------------------------------
// Pembacaan Tombol Fisik Pakan Manual (Debounce + Anti-Spam)
// -------------------------------------------------------------
void checkHardwareButton() {
  unsigned long now = millis();
  if (now < 3000) {
    extButtonIrqLatched = false;
    return; // Abaikan kondisi pin sesaat setelah booting
  }

  // 1. Cek Tombol Eksternal di PIN_FEED_BUTTON (GPIO 13 / D7) via Interrupt Latch + Polling
  bool irqTriggered = extButtonIrqLatched;
  if (irqTriggered) {
    extButtonIrqLatched = false;
  }

  int extRaw = digitalRead(PIN_FEED_BUTTON);
  bool extPressed = BUTTON_ACTIVE_LOW ? (extRaw == LOW) : (extRaw == HIGH);
  bool pollTriggered = false;
  if (extPressed) {
    if (extButtonDownSince == 0) extButtonDownSince = now;
    if (!prevExtButtonPressed && (now - extButtonDownSince >= 25)) {
      prevExtButtonPressed = true;
      pollTriggered = true;
    }
  } else {
    extButtonDownSince = 0;
    prevExtButtonPressed = false;
  }

  if ((irqTriggered || pollTriggered) && (now - lastButtonTriggerMillis >= 1500)) {
    lastButtonTriggerMillis = now;
    prevExtButtonPressed = extPressed;
    Serial.printf("[BUTTON] Tombol fisik pakan manual (GPIO%d / D7) ditekan!\n", PIN_FEED_BUTTON);
    executeFeeding(DEFAULT_FEED_MS, "Manual (Tombol Hardware)");
    extButtonIrqLatched = false;
    lastButtonTriggerMillis = millis();
  }

#if USE_BUILTIN_BOOT_BTN
  // 2. Cek Tombol FLASH/BOOT Bawaan Board (GPIO 0, Active LOW)
  bool bootPressed = (digitalRead(PIN_BUILTIN_BUTTON) == LOW);
  if (bootPressed) {
    if (bootButtonDownSince == 0) bootButtonDownSince = now;
    if (!prevBootButtonPressed && (now - bootButtonDownSince >= 60) && (now - lastButtonTriggerMillis >= 1500)) {
      prevBootButtonPressed = true;
      lastButtonTriggerMillis = now;
      Serial.println(F("[BUTTON] Tombol hardware FLASH/BOOT (GPIO0) ditekan!"));
      executeFeeding(DEFAULT_FEED_MS, "Manual (Tombol Hardware)");
    }
  } else {
    bootButtonDownSince = 0;
    prevBootButtonPressed = false;
  }
#endif
}

// -------------------------------------------------------------
// Cek Ketersediaan Pakan di Hopper via Sensor IR FC-51 (GPIO12 / D6)
// Bila tidak ada benda/makanan terdeteksi dalam jarak <= 65 mm -> dianggap Pakan Habis
// -------------------------------------------------------------
bool isFeedStockAvailable() {
  int hits = 0;
  for (int i = 0; i < 5; i++) {
    int raw = digitalRead(PIN_IR_FEED);
    bool detected = IR_FEED_ACTIVE_LOW ? (raw == LOW) : (raw == HIGH);
    if (detected) hits++;
    delay(3);
  }
  bool available = (hits >= 3);
  lastFeedStockOk = available;
  return available;
}

// -------------------------------------------------------------
// Cek Keamanan Level Air Kolam (Float Switch Interlock)
// -------------------------------------------------------------
bool isWaterLevelSafe() {
  int sensorVal = digitalRead(PIN_FLOAT_SWITCH);
  // Jika FLOAT_ACTIVE_LOW = true, maka sensor LOW menandakan air aman
  bool safe = (FLOAT_ACTIVE_LOW) ? (sensorVal == LOW) : (sensorVal == HIGH);
  lastLevelOk = safe;
  return safe;
}

// -------------------------------------------------------------
// Eksekusi Pakan Motor Servo Pelet dengan Aturan Keselamatan Lokal (PRD F-07 & F-09)
// -------------------------------------------------------------
void executeFeeding(int durationMs, const char* source) {
  // Batasi durasi pakan dalam batas toleransi aman
  durationMs = constrain(durationMs, MIN_FEED_DURATION_MS, MAX_FEED_DURATION_MS);

  // 1. PROTEKSI LEVEL AIR (Float Switch)
  if (!isWaterLevelSafe()) {
    Serial.println(F("[SAFETY INTERLOCK] BAHAYA: Level air kolam rendah! Aksi pakan DIBATALKAN."));
    
    StaticJsonDocument<192> skipDoc;
    skipDoc["reason"] = "low_level";
    skipDoc["source"] = source;
    skipDoc["duration_ms"] = durationMs;
    char buffer[192];
    serializeJson(skipDoc, buffer);
    publishOrQueueFeedEvent(true, buffer);
    return;
  }

  // 2. PROTEKSI SUHU AIR EKSTREM (PRD Section 7 & F-07: 24 - 32 C)
  if (hasValidTemperature && (lastTemperature < thresholdTempMin || lastTemperature > thresholdTempMax)) {
    Serial.printf("[SAFETY INTERLOCK] BAHAYA: Suhu air abnormal (%.1f C di luar rentang %.1f-%.1f C)! Pakan DITUNDA.\n",
                  lastTemperature, thresholdTempMin, thresholdTempMax);
    
    StaticJsonDocument<192> skipDoc;
    skipDoc["reason"] = "temperature_out_of_range";
    skipDoc["source"] = source;
    skipDoc["duration_ms"] = durationMs;
    skipDoc["temp"] = lastTemperature;
    char buffer[192];
    serializeJson(skipDoc, buffer);
    publishOrQueueFeedEvent(true, buffer);
    return;
  }

  // 3. PROTEKSI JEDA MINIMAL COOLDOWN (Hanya berlaku untuk jadwal otomatis, pakan manual selalu aktif)
  if (hasFedBefore && strstr(source, "Manual") == NULL && strstr(source, "Tombol") == NULL) {
    unsigned long elapsedMs = millis() - lastFeedSuccessMillis;
    unsigned long requiredGapMs = minGapMinutes * 60000UL;
    if (elapsedMs < requiredGapMs) {
      Serial.printf("[SAFETY INTERLOCK] Jeda %lu menit belum terpenuhi! Pakan DITUNDA.\n", minGapMinutes);
      
      StaticJsonDocument<192> skipDoc;
      skipDoc["reason"] = "cooldown_active";
      skipDoc["source"] = source;
      skipDoc["duration_ms"] = durationMs;
      char buffer[192];
      serializeJson(skipDoc, buffer);
      publishOrQueueFeedEvent(true, buffer);
      return;
    }
  }

  Serial.printf("[FEEDER] Mengaktifkan motor servo selama %d ms (Pemicu: %s)...\n", durationMs, source);
  
  // Indikator visual aktif
  digitalWrite(PIN_LED_STATUS, LOW); // Nyalakan LED

  // Hubungkan servo tetap aktif dari setup() agar sinyal PWM stabil di D1 tanpa gangguan stop/start waveform
  Serial.printf("[SERVO] GPIO%d (D1) -> buka %d deg (%d ms)...\n", PIN_SERVO, SERVO_ANGLE_OPEN, durationMs);
  feederServo.write(SERVO_ANGLE_OPEN);   // Putar tuas pelet ke posisi buka
  delay(durationMs);
  Serial.printf("[SERVO] GPIO%d (D1) -> tutup %d deg...\n", PIN_SERVO, SERVO_ANGLE_CLOSED);
  feederServo.write(SERVO_ANGLE_CLOSED); // Kembalikan ke posisi tertutup
  delay(350);                            // Beri waktu agar servo kembali ke posisi tertutup

  digitalWrite(PIN_LED_STATUS, HIGH); // Matikan LED
  lastFeedSuccessMillis = millis();
  hasFedBefore = true;
  Serial.println(F("[FEEDER] Pakan pelet selesai diberikan."));

  // Publikasikan konfirmasi sukses ke MQTT (atau antrekan bila sedang offline agar log history tetap lengkap)
  time_t now = time(nullptr);
  StaticJsonDocument<256> logDoc;
  logDoc["ts"] = (unsigned long)now;
  logDoc["result"] = "done";
  logDoc["source"] = source;
  logDoc["duration_ms"] = durationMs;
  logDoc["reason"] = (strstr(source, "Tombol") != NULL)
    ? "Selesai: Tombol fisik hardware ditekan"
    : "Selesai tepat waktu";
  char buffer[256];
  serializeJson(logDoc, buffer);
  publishOrQueueFeedEvent(false, buffer);
}

// -------------------------------------------------------------
// Pengecekan Jadwal Pakan Lokal Berbasis Jam Real-Time
// -------------------------------------------------------------
void checkScheduledFeeding() {
  time_t now = time(nullptr);
  // Abaikan cek jadwal bila waktu NTP belum tersinkron (mencegah jam epoch 1970 07:00 WIB memicu pakan)
  if (now < 1700000000L) {
    return;
  }

  struct tm timeinfo;
  gmtime_r(&now, &timeinfo);

  int currentHour = (timeinfo.tm_hour + TIMEZONE_OFFSET_HOURS) % 24;
  int currentMinute = timeinfo.tm_min;

  // Cek sekali per menit saja agar pakan tidak terulang berkali-kali di menit yang sama
  if (currentMinute == lastFeedMinute) {
    return;
  }

  char currentClockStr[6];
  snprintf(currentClockStr, sizeof(currentClockStr), "%02d:%02d", currentHour, currentMinute);

  for (int i = 0; i < totalSchedules; i++) {
    if (schedules[i].enabled && strcmp(schedules[i].timeStr, currentClockStr) == 0) {
      Serial.printf("[JADWAL TERPICU] Jam: %s cocok dengan Jadwal ID #%d!\n", currentClockStr, schedules[i].id);
      lastFeedMinute = currentMinute;
      executeFeeding(schedules[i].durationMs, "Jadwal Otomatis (ESP LittleFS)");
      break;
    }
  }
}

// -------------------------------------------------------------
// Baca Sensor & Publikasikan Telemetri ke Broker MQTT
// -------------------------------------------------------------
void sendTelemetry() {
  // 1. Baca sensor suhu DS18B20 (coba inisialisasi ulang otomatis bila bus baru tersambung)
  if (tempSensor.getDeviceCount() == 0) {
    tempSensor.begin();
    tempSensor.setResolution(11);
  }
  tempSensor.requestTemperatures();
  float tempC = tempSensor.getTempCByIndex(0);

  // Filter nilai jika pembacaan gagal/kabel terlepas (-127.0°C atau 85.0°C power-on reset)
  static int dsFailCount = 0;
  if (tempC > -50.0 && tempC < 85.0) {
    lastTemperature = tempC;
    hasValidTemperature = true;
    dsFailCount = 0;
  } else {
    hasValidTemperature = false;
    dsFailCount++;
    Serial.printf("[DS18B20] PERINGATAN: Sensor tidak terbaca (raw=%.1f C di GPIO%d). Cek kabel & pull-up 4.7k!\n",
                  tempC, PIN_DS18B20);
    if (dsFailCount % 4 == 1) {
#if defined(ESP32)
      const int scanPins[] = {12, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33};
      const int scanCount = 16;
#else
      const int scanPins[] = {12, 13, 14, 15};
      const int scanCount = 4;
#endif
      bool foundElsewhere = false;
      for (int i = 0; i < scanCount; i++) {
        int candidate = scanPins[i];
        if (candidate == PIN_DS18B20 || candidate == PIN_SERVO || candidate == PIN_LED_STATUS || candidate == PIN_FLOAT_SWITCH || candidate == PIN_FEED_BUTTON || candidate == PIN_IR_FEED) continue;
        OneWire probeBus(candidate);
        uint8_t probeAddr[8];
        if (probeBus.search(probeAddr)) {
          Serial.printf("[DS18B20 SCAN] DITEMUKAN sensor di GPIO%d! Pindahkan kabel DATA ke GPIO%d atau ubah config.h.\n",
                        candidate, PIN_DS18B20);
          foundElsewhere = true;
        }
      }
      if (!foundElsewhere) {
        Serial.println(F("[DS18B20 SCAN] Tidak ada sensor di pin lain -> cek kabel DATA/3.3V/GND & resistor pull-up 4.7k!"));
      }
    }
  }

  // 2. Baca status pelampung air & sensor IR stok pakan (batas 65 mm)
  bool levelOk = isWaterLevelSafe();
  bool feedOk = isFeedStockAvailable();

  // 3. Baca kekuatan sinyal WiFi
  int rssi = WiFi.RSSI();

  // 4. Susun JSON telemetri standar SiPIO
  StaticJsonDocument<256> doc;
  doc["temp"] = hasValidTemperature ? (round(lastTemperature * 10) / 10.0) : 0.0;
  doc["temp_valid"] = hasValidTemperature;
  doc["level_ok"] = levelOk;
  doc["feed_ok"] = feedOk;
  doc["feed_empty"] = !feedOk;
  doc["ir_threshold_mm"] = IR_DETECT_DISTANCE_MM;
  doc["rssi"] = rssi;
  doc["uptime"] = millis() / 1000;

  char jsonBuffer[256];
  serializeJson(doc, jsonBuffer);

  if (mqttClient.connected()) {
    mqttClient.publish(TOPIC_TELEMETRY, jsonBuffer);
  }

  if (hasValidTemperature) {
    Serial.printf("[TELEMETRI] Suhu: %.1f°C | Air: %s | Pakan(IR %dmm): %s | WiFi: %d dBm\n",
                  lastTemperature, levelOk ? "AMAN" : "RENDAH", IR_DETECT_DISTANCE_MM,
                  feedOk ? "ADA" : "HABIS", rssi);
  } else {
    Serial.printf("[TELEMETRI] Suhu: TIDAK TERDETEKSI | Air: %s | Pakan(IR %dmm): %s | WiFi: %d dBm\n",
                  levelOk ? "AMAN" : "RENDAH", IR_DETECT_DISTANCE_MM,
                  feedOk ? "ADA" : "HABIS", rssi);
  }
}

// -------------------------------------------------------------
// Manajemen Jadwal Offline di LittleFS Flash Memory
// -------------------------------------------------------------
void loadSchedulesFromFS() {
  if (!LittleFS.exists("/schedules.json")) {
    Serial.println(F("[LittleFS] Belum ada file schedules.json. Menggunakan default."));
    totalSchedules = 2;
   schedules[0].id = 1;
    strncpy(schedules[0].timeStr, "07:00", 5);
    schedules[0].timeStr[5] = '\0';
    schedules[0].durationMs = DEFAULT_FEED_MS;
    schedules[0].enabled = true;

    schedules[1].id = 2;
    strncpy(schedules[1].timeStr, "16:30", 5);
    schedules[1].timeStr[5] = '\0';
    schedules[1].durationMs = DEFAULT_FEED_MS;
    schedules[1].enabled = true;
    return;
  }

  File f = LittleFS.open("/schedules.json", "r");
  if (!f) {
    Serial.println(F("[LittleFS] Gagal membuka schedules.json untuk dibaca."));
    return;
  }

  DynamicJsonDocument doc(1024);
  DeserializationError err = deserializeJson(doc, f);
  f.close();

  if (err) {
    Serial.println(F("[LittleFS] Format JSON korup."));
    return;
  }

  JsonArray arr = doc.as<JsonArray>();
  totalSchedules = 0;
  for (JsonObject item : arr) {
    if (totalSchedules >= MAX_SCHEDULES) break;
    schedules[totalSchedules].id = item["id"] | 0;
    const char* t = item["time"] | "07:00";
    strncpy(schedules[totalSchedules].timeStr, t, 5);
    schedules[totalSchedules].timeStr[5] = '\0';
    schedules[totalSchedules].durationMs = item["duration_ms"] | DEFAULT_FEED_MS;
    schedules[totalSchedules].enabled = item["enabled"] | true;
    totalSchedules++;
  }

  Serial.printf("[LittleFS] Berhasil memuat %d jadwal pakan dari flash storage.\n", totalSchedules);
  for (int i = 0; i < totalSchedules; i++) {
    Serial.printf("   - Jadwal #%d: Jam %s (%d ms) [%s]\n",
                  schedules[i].id, schedules[i].timeStr, schedules[i].durationMs,
                  schedules[i].enabled ? "AKTIF" : "NONAKTIF");
  }
}

void saveSchedulesToFS(const char* jsonString) {
  File f = LittleFS.open("/schedules.json", "w");
  if (!f) {
    Serial.println(F("[LittleFS] Gagal membuka schedules.json untuk ditulis."));
    return;
  }
  f.print(jsonString);
  f.close();
  Serial.println(F("[LittleFS] Jadwal baru berhasil disimpan ke flash memory."));
}
