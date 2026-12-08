/**
 * SiPIO - Smart Fish Feeder & Pond Monitoring
 * Node: ESP32-CAM AI-Thinker Module
 * File: config.h
 */

#ifndef SIPIO_CAM_CONFIG_H
#define SIPIO_CAM_CONFIG_H

// -------------------------------------------------------------
// 1. Kredensial WiFi Kolam
// -------------------------------------------------------------
const char* WIFI_SSID     = "SIPIO";
const char* WIFI_PASSWORD = "SIPIOKUAT123";

// -------------------------------------------------------------
// 2. Kredensial Backend Server FastAPI SiPIO
// -------------------------------------------------------------
const char* SERVER_HOST   = "10.50.243.49";
const int   SERVER_PORT   = 8000;
const char* UPLOAD_PATH   = "/api/camera/upload";

// Area pemantauan: "kolam" (permukaan air kolam) atau "hopper" (wadah pelet)
const char* CAMERA_AREA   = "kolam";

// Interval otomatis pengambilan dan pengunggahan foto (detik)
const int CAPTURE_INTERVAL_SEC = 300;

// -------------------------------------------------------------
// 3. Konfigurasi Lampu Kilat (Flash LED GPIO4)
// -------------------------------------------------------------
#define USE_FLASH_LED     false
#define FLASH_LED_PIN     4

// -------------------------------------------------------------
// 4. Konfigurasi Servo Pan Kamera (Kolam <-> Hopper)
// -------------------------------------------------------------
#define PIN_CAMERA_SERVO     13    // GPIO 13 untuk sinyal servo pada AI-Thinker ESP32-CAM
#define SERVO_LEDC_CHANNEL   8     // Channel >= 8 (Low-Speed) agar tidak bentrok Timer 0 Kamera
#define SERVO_ANGLE_KOLAM    0     // Sudut default servo menghadap Permukaan Akuarium / Kolam (0-180)
#define SERVO_ANGLE_HOPPER   180   // Sudut servo menghadap Wadah Pakan / Hopper (0-180)
#define SERVO_SETTLE_MS      800   // Waktu tunggu mekanik servo stabil sebelum jepret (ms)

// -------------------------------------------------------------
// 5. Pin Mapping AI-Thinker ESP32-CAM (OV2640 Sensor)
// -------------------------------------------------------------
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27

#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

#endif // SIPIO_CAM_CONFIG_H