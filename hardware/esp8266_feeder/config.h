#ifndef SIPIO_CONFIG_H
#define SIPIO_CONFIG_H

const char* WIFI_SSID     = "SIPIO";
const char* WIFI_PASSWORD = "SIPIOKUAT123";

const char* MQTT_SERVER   = "10.50.243.49";
const int   MQTT_PORT     = 1883;
const char* MQTT_USER     = "";
const char* MQTT_PASSWORD = "";
const char* MQTT_CLIENT_ID= "sipio_esp8266_feeder";

const char* TOPIC_TELEMETRY   = "fish/feeder01/telemetry";
const char* TOPIC_STATUS      = "fish/feeder01/status";
const char* TOPIC_COMMAND     = "fish/feeder01/cmd/feed";
const char* TOPIC_EVENT_FEED  = "fish/feeder01/event/feed";
const char* TOPIC_EVENT_SKIP  = "fish/feeder01/event/skip";
const char* TOPIC_SCHEDULES   = "fish/feeder01/cfg/schedule";
const char* TOPIC_THRESHOLDS  = "fish/feeder01/cfg/thresholds";

#define PIN_DS18B20         4
#define PIN_FLOAT_SWITCH    14
#define FLOAT_ACTIVE_LOW    false // false: HIGH = air aman, LOW = air rendah (dibalik)
#define PIN_SERVO           5
#define PIN_LED_STATUS      2
#define PIN_IR_FEED           12    // Sensor IR FC-51 pendeteksi pakan (D6 NodeMCU / GPIO12)
#define IR_FEED_ACTIVE_LOW    true  // true: OUT=LOW saat ada benda/pakan <= 65mm, HIGH (>65mm kosong) = pakan habis
#define IR_DETECT_DISTANCE_MM 65    // Jarak acuan kalibrasi trimpot FC-51 (mm)
#define PIN_FEED_BUTTON     13    // Tombol fisik pakan manual (D7 NodeMCU / GPIO13 ESP32, ke GND)
#define BUTTON_ACTIVE_LOW   true
#define USE_BUILTIN_BOOT_BTN true // Izinkan tombol FLASH/BOOT bawaan board (GPIO0) untuk pakan manual
#define PIN_BUILTIN_BUTTON  0

#define DEFAULT_TEMP_MIN    24.0
#define DEFAULT_TEMP_MAX    32.0
#define DEFAULT_MIN_GAP_MIN 30

#define TIMEZONE_OFFSET_HOURS 7
#define NTP_SERVER_PRIMARY    "pool.ntp.org"
#define NTP_SERVER_BACKUP     "id.pool.ntp.org"

#define TELEMETRY_INTERVAL_MS 5000

#define MIN_FEED_DURATION_MS  200
#define MAX_FEED_DURATION_MS  5000
#define DEFAULT_FEED_MS       750

#define SERVO_ANGLE_CLOSED    90    // Sudut default / posisi tutup hopper pakan
#define SERVO_ANGLE_OPEN      0     // Sudut buka penuh 90 deg (90 -> 0 deg) saat memberi pakan

#endif