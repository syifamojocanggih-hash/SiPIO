/**
 * SiPIO - Sistem Pemantau Ikan Otomatis (IoT)
 * Node: ESP32-CAM AI-Thinker Snapshot & Stream Node
 *
 * Fitur Utama:
 * 1. Sensor Kamera OmniVision OV2640 dengan Akselerasi PSRAM
 * 2. Pengambilan Snapshot Otomatis Berkala (Resolusi SXGA 1280x1024 / HD)
 * 3. Pengunggahan Foto via HTTP POST Multipart/Form-Data ke FastAPI Backend
 * 4. Kompatibilitas dengan Dashboard PWA SiPIO Real-Time
 * 5. Fitur Pengaktifan Lampu Kilat Flash LED (Opsional untuk malam hari)
 */

#include "esp_camera.h"
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiUdp.h>
#include <WebServer.h>
#include <HTTPClient.h>

// Muat konfigurasi (jika config.h belum ada, gunakan config.h.example)
#if __has_include("config.h")
  #include "config.h"
#else
  #include "config.h.example"
#endif

#define STATUS_LED_PIN 33    // LED merah kecil bawaan AI-Thinker ESP32-CAM (Active LOW: LOW = Nyala)
#define FLASH_LEDC_CHANNEL 9 // Channel PWM Low-Speed khusus Flash LED (aman dari Kamera Timer 0)
#define FLASH_PWM_DUTY 115   // Kecerahan Flash ~45% (115/255) agar terang tanpa bikin tegangan drop saat jepret

// -------------------------------------------------------------
// Wrapper PWM Servo 50Hz ESP32 (Channel Low-Speed >= 8 agar aman dari Kamera XCLK Timer 0)
// -------------------------------------------------------------
class SiPIOCamServo {
  int _pin = -1;
public:
  bool attach(int pin, uint8_t channel = SERVO_LEDC_CHANNEL) {
    _pin = pin;
    return ledcAttachChannel(_pin, 50, 14, channel);
  }
  void write(int angle) {
    if (_pin < 0) return;
    int clamped = constrain(angle, 0, 180);
    uint32_t pulseUs = 500 + ((uint32_t)clamped * 1900) / 180;
    uint32_t duty = (pulseUs * 16383UL) / 20000UL;
    ledcWrite(_pin, duty);
  }
  void relax() {
    if (_pin >= 0) {
      ledcWrite(_pin, 0);
    }
  }
};

// -------------------------------------------------------------
// Variabel Timer & State
// -------------------------------------------------------------
unsigned long lastCaptureMillis = 0;
unsigned long lastWifiRetryMillis = 0;
unsigned long lastPollMillis = 0;
bool isCameraInitialized = false;
bool initialPhotoUploaded = false;
SiPIOCamServo camServo;
char currentServoArea[16] = "";
WiFiUDP sipioUdp;
char runtimeServerHost[40] = "";
bool udpDiscoveryStarted = false;
unsigned long lastDiscoverSendMillis = 0;
bool serverConnectedOk = false;
bool serverDiscoveredViaUdp = false;
WebServer localCamServer(80);
bool localFlashOn = false;

// -------------------------------------------------------------
// Prototipe Fungsi
// -------------------------------------------------------------
bool initCamera();
void initWiFi();
void reconnectWiFi();
void setFlashLed(bool on);
void checkSipioServerDiscovery();
bool aimCameraServo(const char* area, bool forceMove = false);
void notifyServoReady(const char* area);
bool captureAndUploadPhoto(const char* areaOverride = nullptr, bool flashOverride = false);
void pollCaptureCommand();

// =============================================================
// SETUP
// =============================================================
void setup() {
  // Matikan brownout detector agar ESP32-CAM tidak reboot berulang saat kamera + WiFi menarik arus besar
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);

  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(STATUS_LED_PIN, LOW); // Nyalakan LED merah tanda board mulai boot dengan daya stabil

  // Beri jeda singkat agar catu daya eksternal (5V/adaptor) benar-benar stabil sebelum sensor & WiFi aktif
  delay(1200);

  Serial.begin(115200);
  Serial.println();
  Serial.println(F("=========================================="));
  Serial.println(F("   SiPIO - ESP32-CAM Camera Node Memulai  "));
  Serial.println(F("=========================================="));

  // Pastikan Flash LED mati saat standby sebelum inisialisasi kamera
  pinMode(FLASH_LED_PIN, OUTPUT);
  digitalWrite(FLASH_LED_PIN, LOW);

  // 1. Inisialisasi Sensor Kamera OV2640 lebih dulu dalam kondisi bus & LEDC bersih
  isCameraInitialized = initCamera();
  if (!isCameraInitialized) {
    Serial.println(F("[KAMERA] KRITIS: Inisialisasi kamera OV2640 gagal! Periksa kabel pita & konektor hitam."));
  } else {
    Serial.println(F("[KAMERA] Kamera OV2640 berhasil diinisialisasi."));
  }

  // 2. Hubungkan ke Jaringan WiFi Kolam lebih dulu sebelum menggerakkan servo (mencegah drop arus saat boot)
  strlcpy(runtimeServerHost, SERVER_HOST, sizeof(runtimeServerHost));
  initWiFi();
  if (WiFi.status() == WL_CONNECTED) {
    // Cari IP server backend via UDP seketika setelah WiFi terhubung agar foto perdana tidak nyangkut ke IP lama
    unsigned long waitStart = millis();
    while (!serverDiscoveredViaUdp && (millis() - waitStart < 1500UL)) {
      checkSipioServerDiscovery();
      if (serverDiscoveredViaUdp) break;
      delay(50);
    }
  }

  // 3. Aktifkan PWM halus Flash LED (~45% di Low-Speed ch 9) & Servo Pan (Low-Speed ch 8)
  ledcAttachChannel(FLASH_LED_PIN, 5000, 8, FLASH_LEDC_CHANNEL);
  setFlashLed(false);

  // 3. Inisialisasi Servo Pan Kamera di GPIO13 (channel Low-Speed 8) & arahkan ke posisi awal
  if (camServo.attach(PIN_CAMERA_SERVO, SERVO_LEDC_CHANNEL)) {
    Serial.printf("[SERVO] PWM servo siap di GPIO%d (LEDC ch %d).\n", PIN_CAMERA_SERVO, SERVO_LEDC_CHANNEL);
    aimCameraServo(CAMERA_AREA, true);
  } else {
    Serial.printf("[SERVO] PERINGATAN: Gagal inisialisasi PWM servo di GPIO%d!\n", PIN_CAMERA_SERVO);
  }

  // 4. Ambil dan unggah foto pertama saat booting
  if (isCameraInitialized && WiFi.status() == WL_CONNECTED) {
    Serial.println(F("[BOOT] Mengambil foto perdana kolam..."));
    initialPhotoUploaded = captureAndUploadPhoto();
    lastCaptureMillis = millis();
  }

  // 5. Web server lokal ESP32-CAM (http://<IP-Kamera>/) untuk uji cepat & live capture dari browser
  localCamServer.on("/", []() {
    String html = F("<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
                    "<title>SiPIO ESP32-CAM</title><style>body{font-family:sans-serif;text-align:center;background:#f2f2f2;margin-top:20px}"
                    "img{max-width:95%;border:3px solid #2c3e50;border-radius:8px;margin-top:10px}"
                    "button{background:#0284c7;color:#fff;border:none;padding:12px 24px;font-size:16px;border-radius:8px;cursor:pointer;margin:6px}</style></head>"
                    "<body><h2>SiPIO Kamera Kolam (ESP32-CAM)</h2>"
                    "<div><button onclick=\"document.getElementById('f').src='/capture?t='+Date.now()\">Ambil Foto Baru</button>"
                    "<button onclick=\"fetch('/flash').then(r=>r.text()).then(t=>document.getElementById('s').innerText=t)\">Toggle Flash</button></div>"
                    "<p id='s'>Siap</p><img id='f' src='/capture'></body></html>");
    localCamServer.send(200, "text/html", html);
  });
  localCamServer.on("/capture", []() {
    if (!isCameraInitialized) {
      localCamServer.send(500, "text/plain", "Kamera belum terinisialisasi!");
      return;
    }
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) {
      localCamServer.send(500, "text/plain", "Gagal mengambil gambar dari kamera!");
      return;
    }
    localCamServer.setContentLength(fb->len);
    localCamServer.send(200, "image/jpeg", "");
    WiFiClient client = localCamServer.client();
    client.write(fb->buf, fb->len);
    esp_camera_fb_return(fb);
  });
  localCamServer.on("/flash", []() {
    localFlashOn = !localFlashOn;
    setFlashLed(localFlashOn);
    localCamServer.send(200, "text/plain", localFlashOn ? "Flash: NYALA" : "Flash: MATI");
  });
  localCamServer.begin();
  Serial.println(F("[HTTP LOKAL] Web test kamera aktif di port 80 (/capture, /flash)."));
}

// =============================================================
// MAIN LOOP
// =============================================================
void loop() {
  localCamServer.handleClient();
  unsigned long currentMillis = millis();

  // Pastikan koneksi WiFi tetap aktif (coba ulang tiap 10 detik tanpa reset ulang netstack)
  if (WiFi.status() != WL_CONNECTED) {
    udpDiscoveryStarted = false;
    serverConnectedOk = false;
    serverDiscoveredViaUdp = false;
    digitalWrite(STATUS_LED_PIN, (currentMillis / 300) % 2 == 0 ? LOW : HIGH); // Kedip pelan saat cari WiFi
    if (currentMillis - lastWifiRetryMillis >= 10000UL) {
      lastWifiRetryMillis = currentMillis;
      Serial.println(F("[WiFi] Terputus. Menghubungkan ulang..."));
      reconnectWiFi();
    }
  } else {
    digitalWrite(STATUS_LED_PIN, LOW); // Nyala stabil saat WiFi terhubung
    checkSipioServerDiscovery();
  }

  // Kirim foto perdana otomatis jika baru berhasil konek WiFi di loop()
  if (!initialPhotoUploaded && isCameraInitialized && WiFi.status() == WL_CONNECTED) {
    Serial.println(F("[BOOT] WiFi tersambung, mengambil foto perdana kolam..."));
    initialPhotoUploaded = captureAndUploadPhoto();
    lastCaptureMillis = millis();
  }

  // Polling perintah jepret & arah servo dari Web Dashboard setiap 1 detik (+ heartbeat online)
  if (WiFi.status() == WL_CONNECTED && (currentMillis - lastPollMillis >= 1000UL)) {
    lastPollMillis = currentMillis;
    pollCaptureCommand();
  }

  // Pengambilan dan pengunggahan foto snapshot secara periodik
  unsigned long intervalMs = (unsigned long)CAPTURE_INTERVAL_SEC * 1000UL;

  if (currentMillis - lastCaptureMillis >= intervalMs) {
    lastCaptureMillis = currentMillis;

    if (isCameraInitialized && WiFi.status() == WL_CONNECTED) {
      Serial.println(F("[TIMER] Memulai siklus pengambilan foto terjadwal..."));
      captureAndUploadPhoto();
    }
  }

  delay(10);
}

// -------------------------------------------------------------
// Inisialisasi Sensor Kamera OV2640 & Konfigurasi PSRAM
// -------------------------------------------------------------
bool initCamera() {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0       = Y2_GPIO_NUM;
  config.pin_d1       = Y3_GPIO_NUM;
  config.pin_d2       = Y4_GPIO_NUM;
  config.pin_d3       = Y5_GPIO_NUM;
  config.pin_d4       = Y6_GPIO_NUM;
  config.pin_d5       = Y7_GPIO_NUM;
  config.pin_d6       = Y8_GPIO_NUM;
  config.pin_d7       = Y9_GPIO_NUM;
  config.pin_xclk     = XCLK_GPIO_NUM;
  config.pin_pclk     = PCLK_GPIO_NUM;
  config.pin_vsync    = VSYNC_GPIO_NUM;
  config.pin_href     = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn     = PWDN_GPIO_NUM;
  config.pin_reset    = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;

  // Konfigurasi buffer & XCLK berdasarkan keberadaan memori PSRAM
  if (psramFound()) {
    Serial.println(F("[PSRAM] Memori PSRAM terdeteksi (4MB). Menggunakan resolusi SXGA (HD)."));
    config.xclk_freq_hz = 20000000;
    config.frame_size   = FRAMESIZE_SXGA;  // 1280 x 1024 (resolusi tinggi paling stabil untuk OV2640 + PSRAM)
    config.jpeg_quality = 10;              // Nilai 8-12: makin kecil makin bagus kualitasnya, file makin besar
    config.fb_count     = 2;
    config.fb_location  = CAMERA_FB_IN_PSRAM;
    config.grab_mode    = CAMERA_GRAB_LATEST;
  } else {
    Serial.println(F("[PSRAM] Peringatan: PSRAM tidak terdeteksi. Menggunakan resolusi QVGA (DRAM, XCLK 10MHz)."));
    config.xclk_freq_hz = 10000000;       // 10MHz lebih stabil untuk DMA DRAM (mencegah FB-OVF / frame NULL)
    config.frame_size   = FRAMESIZE_QVGA; // 320 x 240
    config.jpeg_quality = 15;
    config.fb_count     = 1;
    config.fb_location  = CAMERA_FB_IN_DRAM;
    config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;
  }

  // Power-cycle sensor OV2640 via pin PWDN (GPIO 32) agar sensor bersih dari status hang/brownout sebelumnya
  if (PWDN_GPIO_NUM >= 0) {
    pinMode(PWDN_GPIO_NUM, OUTPUT);
    digitalWrite(PWDN_GPIO_NUM, HIGH);
    delay(120);
    digitalWrite(PWDN_GPIO_NUM, LOW);
    delay(120);
  }

  // Jalankan inisialisasi driver kamera (coba ulang 1x dengan resolusi lebih ringan bila percobaan pertama gagal)
  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("[KAMERA] Percobaan 1 gagal (Kode error: 0x%x - %s). Mencoba reset PWDN + resolusi lebih ringan...\n",
                  err, esp_err_to_name(err));
    esp_camera_deinit();
    if (PWDN_GPIO_NUM >= 0) {
      digitalWrite(PWDN_GPIO_NUM, HIGH);
      delay(150);
      digitalWrite(PWDN_GPIO_NUM, LOW);
      delay(150);
    }
    config.xclk_freq_hz = 10000000;
    // Jika gagal di SXGA, turunkan ke XGA (lebih ringan di buffer, masih jauh lebih tajam dari VGA)
    config.frame_size = FRAMESIZE_XGA; // 1024 x 768
    err = esp_camera_init(&config);
  }

  if (err != ESP_OK) {
    Serial.printf("[KAMERA] Gagal inisialisasi driver (Kode error: 0x%x - %s)\n",
                  err, esp_err_to_name(err));
    return false;
  }

  // Optimalisasi sensor gambar OV2640 untuk kondisi pencahayaan kolam luar ruangan
  sensor_t *s = esp_camera_sensor_get();
  if (s != NULL) {
    s->set_brightness(s, 1);     // Sedikit lebih terang (-2 s/d 2)
    s->set_contrast(s, 1);       // Kontras tinggi untuk tekstur pelet & riak air
    s->set_saturation(s, 1);     // Warna air dan ikan alami
    s->set_whitebal(s, 1);       // Auto White Balance aktif
    s->set_awb_gain(s, 1);       // AWB Gain aktif
    s->set_wb_mode(s, 0);        // Mode Auto
    s->set_sharpness(s, 1);      // Sedikit tajamkan tepi (0-2) agar detail pelet/sisik lebih terlihat
    s->set_denoise(s, 1);        // Kurangi noise di resolusi tinggi tanpa membuat gambar terlalu lembek
  }

  return true;
}

// -------------------------------------------------------------
// Pengaturan & Koneksi WiFi Kolam
// -------------------------------------------------------------
void initWiFi() {
  Serial.printf("[WiFi] Menghubungkan ke SSID: %s ", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    digitalWrite(STATUS_LED_PIN, (attempts % 2 == 0) ? LOW : HIGH); // Kedip cepat saat connecting
    delay(500);
    Serial.print(F("."));
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    digitalWrite(STATUS_LED_PIN, LOW); // Nyala stabil saat WiFi berhasil konek
    Serial.println();
    Serial.printf("[WiFi] Terhubung! IP Kamera: %s | RSSI: %d dBm\n",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI());
  } else {
    digitalWrite(STATUS_LED_PIN, HIGH);
    Serial.println();
    Serial.println(F("[WiFi] Gagal terhubung ke WiFi. Mencoba lagi dalam 10 detik."));
  }
}

void reconnectWiFi() {
  WiFi.reconnect();

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 14) {
    delay(400);
    Serial.print(F("."));
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println();
    Serial.printf("[WiFi] Terhubung ulang! IP Kamera: %s | RSSI: %d dBm\n",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI());
  } else {
    Serial.println();
    Serial.println(F("[WiFi] Masih belum terhubung. Coba lagi 10 detik lagi."));
  }
}

// -------------------------------------------------------------
// Auto-Discovery IP Laptop/Server SiPIO via UDP Port 8889 / 8888
// -------------------------------------------------------------
static bool extractJsonStringField(const String& json, const char* key, char* outBuf, size_t outSize) {
  String pattern = String("\"") + key + "\"";
  int keyPos = json.indexOf(pattern);
  if (keyPos < 0) return false;
  int colonPos = json.indexOf(':', keyPos + pattern.length());
  if (colonPos < 0) return false;
  int firstQuote = json.indexOf('"', colonPos + 1);
  if (firstQuote < 0) return false;
  int secondQuote = json.indexOf('"', firstQuote + 1);
  if (secondQuote < 0) return false;
  String val = json.substring(firstQuote + 1, secondQuote);
  strlcpy(outBuf, val.c_str(), outSize);
  return true;
}

void checkSipioServerDiscovery() {
  if (!udpDiscoveryStarted) {
    sipioUdp.begin(8889);
    udpDiscoveryStarted = true;
    lastDiscoverSendMillis = 0;
  }

  unsigned long now = millis();
  if (!serverConnectedOk && (lastDiscoverSendMillis == 0 || now - lastDiscoverSendMillis >= 3000UL)) {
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

  String body(pkt);
  if (body.indexOf("\"service\"") < 0 || body.indexOf("sipio") < 0) {
    return;
  }

  char foundIpStr[40] = "";
  IPAddress candidate;
  if (!extractJsonStringField(body, "ip", foundIpStr, sizeof(foundIpStr)) || !candidate.fromString(foundIpStr)) {
    candidate = sipioUdp.remoteIP();
  }

  IPAddress localIp = WiFi.localIP();
  if (candidate[0] != localIp[0] || candidate[1] != localIp[1]) {
    return;
  }

  String candStr = candidate.toString();
  serverDiscoveredViaUdp = true;
  if (strcmp(runtimeServerHost, candStr.c_str()) != 0) {
    strlcpy(runtimeServerHost, candStr.c_str(), sizeof(runtimeServerHost));
    serverConnectedOk = false;
    Serial.printf("[AUTO-IP] Server SiPIO ditemukan otomatis di %s:%d!\n", runtimeServerHost, SERVER_PORT);
  }
}

// -------------------------------------------------------------
// Polling Perintah Jepret On-Demand dari Backend FastAPI SiPIO
// -------------------------------------------------------------
void pollCaptureCommand() {
  WiFiClient pollClient;
  HTTPClient http;
  http.setConnectTimeout(1500);
  http.setTimeout(2000);
  if (!http.begin(pollClient, runtimeServerHost, SERVER_PORT, "/api/camera/poll", false)) {
    serverConnectedOk = false;
    return;
  }

  int httpCode = http.GET();
  if (httpCode != HTTP_CODE_OK) {
    serverConnectedOk = false;
    http.end();
    return;
  }
  serverConnectedOk = true;

  String body = http.getString();
  http.end();

  if (body.indexOf("\"capture\":true") >= 0 || body.indexOf("\"capture\": true") >= 0) {
    bool useFlash = (body.indexOf("\"flash\":true") >= 0 || body.indexOf("\"flash\": true") >= 0);
    const char* reqArea = (body.indexOf("\"hopper\"") >= 0) ? "hopper" : "kolam";
    Serial.printf("[WEB CMD] Perintah jepret diterima (area=%s, flash=%s)...\n", reqArea, useFlash ? "ON" : "OFF");
    if (!isCameraInitialized) {
      isCameraInitialized = initCamera();
    }
    if (isCameraInitialized) {
      captureAndUploadPhoto(reqArea, useFlash);
      lastCaptureMillis = millis();
    } else {
      aimCameraServo(reqArea, false);
      notifyServoReady(reqArea);
    }
  } else if (body.indexOf("\"move\":true") >= 0 || body.indexOf("\"move\": true") >= 0) {
    const char* reqArea = (body.indexOf("\"hopper\"") >= 0) ? "hopper" : "kolam";
    Serial.printf("[WEB CMD] Perintah arahkan servo diterima (area=%s)...\n", reqArea);
    aimCameraServo(reqArea, false);
    notifyServoReady(reqArea);
  }
}

void setFlashLed(bool on) {
  if (!ledcWrite(FLASH_LED_PIN, on ? FLASH_PWM_DUTY : 0)) {
    digitalWrite(FLASH_LED_PIN, on ? HIGH : LOW);
  }
}

void notifyServoReady(const char* area) {
  if (WiFi.status() != WL_CONNECTED) return;
  WiFiClient ackClient;
  HTTPClient http;
  http.setTimeout(1500);
  if (!http.begin(ackClient, runtimeServerHost, SERVER_PORT, "/api/camera/servo-ack", false)) {
    return;
  }
  http.addHeader("Content-Type", "application/json");
  String payload = String("{\"area\":\"") + ((area != nullptr && strcmp(area, "hopper") == 0) ? "hopper" : "kolam") + "\"}";
  http.POST(payload);
  http.end();
}

// -------------------------------------------------------------
// Gerakkan Servo Pan Kamera ke Sudut Area ("kolam" atau "hopper")
// -------------------------------------------------------------
bool aimCameraServo(const char* area, bool forceMove) {
  const char* normalized = (area != nullptr && strcmp(area, "hopper") == 0) ? "hopper" : "kolam";
  if (!forceMove && strcmp(currentServoArea, normalized) == 0) {
    return false;
  }

  int targetAngle = (strcmp(normalized, "hopper") == 0) ? SERVO_ANGLE_HOPPER : SERVO_ANGLE_KOLAM;
  Serial.printf("[SERVO] Mengarahkan kamera ke area '%s' (sudut %d deg)...\n", normalized, targetAngle);
  camServo.write(targetAngle);
  delay(SERVO_SETTLE_MS);
  camServo.relax(); // Matikan sinyal holding PWM setelah posisi tercapai agar tidak jitter / membebani daya

  strlcpy(currentServoArea, normalized, sizeof(currentServoArea));
  return true;
}

// -------------------------------------------------------------
// Ambil Foto Frame Buffer & Kirim via HTTP POST Multipart
// -------------------------------------------------------------
bool captureAndUploadPhoto(const char* areaOverride, bool flashOverride) {
  const char* targetArea = (areaOverride != nullptr && strlen(areaOverride) > 0) ? areaOverride : CAMERA_AREA;

  // 0. Arahkan servo kamera ke area target & buang 1 frame lama bila memakai dual-buffer PSRAM
  bool servoMoved = aimCameraServo(targetArea, false);
  if (servoMoved && psramFound()) {
    camera_fb_t *staleFb = esp_camera_fb_get();
    if (staleFb) {
      esp_camera_fb_return(staleFb);
      delay(50);
    }
  }

  bool turnOnFlash = USE_FLASH_LED || flashOverride;
  // Nyalakan Flash LED sesaat sebelum capture jika diaktifkan
  if (turnOnFlash) {
    setFlashLed(true);
    delay(120); // Waktu sensor menyesuaikan eksposur cahaya tanpa terlalu lama membebani daya
  }

  // 1. Ambil Frame Buffer Foto JPEG dari Kamera (coba ulang dulu sebelum mematikan flash)
  camera_fb_t *fb = nullptr;
  for (int tryIdx = 0; tryIdx < 2 && !fb; tryIdx++) {
    fb = esp_camera_fb_get();
    if (!fb) {
      delay(100);
    }
  }

  // Selalu matikan Flash LED sebelum mencoba reset driver agar arus pulih
  if (turnOnFlash) {
    setFlashLed(false);
  }

  if (!fb) {
    Serial.println(F("[KAMERA] Frame NULL, mencoba re-inisialisasi driver kamera OV2640..."));
    esp_camera_deinit();
    delay(150);
    bool reinitOk = initCamera();
    if (reinitOk) {
      isCameraInitialized = true;
      if (turnOnFlash) {
        setFlashLed(true);
        delay(80);
      }
      fb = esp_camera_fb_get();
      if (turnOnFlash) {
        setFlashLed(false);
      }
    }
  }

  if (!fb) {
    Serial.println(F("[KAMERA] Gagal mengambil tangkapan frame buffer! Periksa kabel pita kamera OV2640 & suplai 5V."));
    return false;
  }

  Serial.printf("[KAMERA] Foto berhasil diambil! Ukuran: %u bytes (%dx%d)\n",
                fb->len, fb->width, fb->height);

  // 2. Hubungkan ke Server Backend FastAPI SiPIO
  WiFiClient client;
  client.setTimeout(5000);
  Serial.printf("[HTTP] Menghubungi server backend %s:%d...\n", runtimeServerHost, SERVER_PORT);

  if (!client.connect(runtimeServerHost, SERVER_PORT, 2000)) {
    serverConnectedOk = false;
    Serial.println(F("[HTTP] Gagal terhubung ke server backend FastAPI!"));
    esp_camera_fb_return(fb);
    return false;
  }
  serverConnectedOk = true;

  // 3. Susun Payload HTTP Multipart/Form-Data
  String boundary = "----WebKitFormBoundarySiPIOEsp32Cam";

  // Field 1: Area ("kolam" atau "hopper")
  String headArea = "--" + boundary + "\r\n" +
                    "Content-Disposition: form-data; name=\"area\"\r\n\r\n" +
                    String(targetArea) + "\r\n";

  // Field 2: File Foto JPEG
  String filename = (String(targetArea) == "hopper") ? "hopper_snap.jpg" : "pond_snap.jpg";
  String headFile = "--" + boundary + "\r\n" +
                    "Content-Disposition: form-data; name=\"file\"; filename=\"" + filename + "\"\r\n" +
                    "Content-Type: image/jpeg\r\n\r\n";

  String tail = "\r\n--" + boundary + "--\r\n";

  // Hitung total panjang konten (Content-Length)
  uint32_t totalLength = headArea.length() + headFile.length() + fb->len + tail.length();

  // 4. Kirim Header HTTP POST
  client.printf("POST %s HTTP/1.1\r\n", UPLOAD_PATH);
  client.printf("Host: %s:%d\r\n", runtimeServerHost, SERVER_PORT);
  client.println(F("User-Agent: ESP32-CAM-SiPIO/1.0"));
  client.printf("Content-Type: multipart/form-data; boundary=%s\r\n", boundary.c_str());
  client.printf("Content-Length: %u\r\n", totalLength);
  client.println(F("Connection: close\r\n"));

  // 5. Kirim Bagian Awal (Metadata Area & Form File Header)
  client.print(headArea);
  client.print(headFile);

  // 6. Kirim Data Biner Gambar JPEG dalam Chunk (per 1024 bytes agar stabil)
  uint8_t *fbBuf = fb->buf;
  size_t fbLen = fb->len;
  size_t chunkSize = 1024;

  for (size_t n = 0; n < fbLen; n += chunkSize) {
    size_t toWrite = (n + chunkSize < fbLen) ? chunkSize : (fbLen - n);
    size_t written = client.write(fbBuf, toWrite);
    if (written == 0 || !client.connected()) {
      Serial.println(F("[HTTP] Koneksi terputus saat mengunggah chunk foto!"));
      esp_camera_fb_return(fb);
      client.stop();
      return false;
    }
    fbBuf += written;
  }

  // 7. Kirim Penutup Boundary Multipart
  client.print(tail);

  // 8. Kembalikan Frame Buffer ke Pool Memori Kamera
  esp_camera_fb_return(fb);

  // 9. Tunggu dan Baca Respons dari Backend FastAPI
  Serial.print(F("[HTTP] Mengunggah foto ke server... "));
  unsigned long timeout = millis();
  while (client.connected() && !client.available()) {
    if (millis() - timeout > 5000) {
      Serial.println(F("TIMEOUT!"));
      client.stop();
      return false;
    }
    delay(20);
  }

  // Periksa Status Respon HTTP (harus HTTP/1.1 200 OK)
  String statusLine = client.readStringUntil('\r');
  Serial.println(statusLine);

  if (statusLine.indexOf("200") >= 0) {
    Serial.println(F("[UPLOAD] SUKSES! Foto kolam berhasil diperbarui di Dashboard SiPIO."));
    client.stop();
    return true;
  } else {
    Serial.printf("[UPLOAD] PERINGATAN: Respons server bukan 200 OK: %s\n", statusLine.c_str());
    client.stop();
    return false;
  }
}