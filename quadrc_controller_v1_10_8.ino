/*
  Проєкт: "квадроцикл з пультом" / QuadRC Controller
  Плата: ESP32
  Вхід радіокерування: CRSF / ELRS, UART2, RX=GPIO16, TX=GPIO17
  Можливості:
    - декодер каналів CRSF, 16 каналів
    - налаштовуване призначення каналів для керма/газу/гальма/передачі/ARM/STOP
    - 3 сервовиходи: газ, гальмо, передача F/N/R
    - рульовий актуатор через BTS7960 зі зворотним зв'язком за датчиком положення (RMT PWM)
    - датчик Холла спідометра
    - captive web portal
    - OTA-оновлення прошивки через веб
    - збереження налаштувань у Preferences / NVS

  Примітки:
    - GPIO35 для датчика швидкості не має внутрішньої підтяжки. Якщо датчик з відкритим колектором, потрібна зовнішня підтяжка.
    - GPIO34 для датчика положення керма працює тільки як вхід і підтримує ADC.
    - PWM сервоприводів формується через RMT, без бібліотеки ESP32Servo.
*/

#include <Arduino.h>
#if __has_include(<esp32-hal-rmt.h>)
  #include <esp32-hal-rmt.h>
#endif
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <Update.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <stdarg.h>

#if __has_include(<esp_arduino_version.h>)
  #include <esp_arduino_version.h>
#endif
#ifndef ESP_ARDUINO_VERSION_MAJOR
  #define ESP_ARDUINO_VERSION_MAJOR 2
#endif

// ===================== PINOUT =====================

#define CRSF_RX_PIN 16
#define CRSF_TX_PIN 17

#define SERVO_THROTTLE_PIN 25
#define SERVO_BRAKE_PIN    26
#define SERVO_GEAR_PIN     27

#define BTS_RPWM_PIN 32
#define BTS_LPWM_PIN 33
#define BTS_REN_PIN  18
#define BTS_LEN_PIN  19

#define STEER_HALL_PIN 34
#define SPEED_HALL_PIN 35
#define SPEED_SENSOR_ENABLED 1

#define BATTERY_ADC_PIN 36
#define LOW_BATTERY_RELAY_PIN 13
#define LOW_BATTERY_RELAY_ACTIVE_LOW true

// Дільник для 6S Li-Ion/LiPo: повна батарея 25.2 В.
// Рекомендована схема підключення:
// +BAT ---[200k]---+---[1k optional]--- GPIO36
//                  |
//                [27k]
//                  |
//                 GND
// GPIO36 ---[100 нФ..1 мкФ]--- GND, конденсатор біля ESP32.
static const float BATTERY_R1_OHM = 200000.0f;
static const float BATTERY_R2_OHM = 27000.0f;
static const float BATTERY_DIVIDER_K = (BATTERY_R1_OHM + BATTERY_R2_OHM) / BATTERY_R2_OHM;
static const float BATTERY_ADC_REF_V = 3.30f;
static const float BATTERY_LOW_THRESHOLD_V = 22.80f;

// Релейні виходи. Якщо GPIO21/22/23 зайняті — змінити тут.
#define RELAY_IGNITION_PIN 21   // замок запалювання
#define RELAY_STARTER_PIN  22   // стартер
#define RELAY_LIGHT_PIN    23   // переднє світло

#define STATUS_LED_PIN 2
#define STATUS_LED_BLINK_MS 250  // перемикання кожні 250 мс = 2 миготіння на секунду

// ===================== PWM =====================

// Сервоприводи переведені на RMT, щоб не залежати від LEDC для 50 Гц PWM.
static const uint32_t SERVO_FRAME_US = 20000;
static const uint32_t SERVO_RMT_TICK_HZ = 1000000;  // 1 tick = 1 мкс
static const uint16_t SERVO_US_MIN_LIMIT = 500;
static const uint16_t SERVO_US_MAX_LIMIT = 2500;

// Логічні ідентифікатори сервовиходів
static const uint8_t CH_SERVO_THROTTLE = 0;
static const uint8_t CH_SERVO_BRAKE    = 1;
static const uint8_t CH_SERVO_GEAR     = 2;

// BTS теж переведено на RMT.
static const uint32_t BTS_PWM_FREQ_HZ = 20000;
static const uint32_t BTS_PWM_PERIOD_US = 1000000UL / BTS_PWM_FREQ_HZ;   // 50 мкс
static const uint32_t BTS_RMT_TICK_HZ = 10000000UL;                      // 0.1 мкс на тик
static const uint16_t BTS_PERIOD_TICKS = BTS_PWM_PERIOD_US * (BTS_RMT_TICK_HZ / 1000000UL);
static const uint16_t BTS_DUTY_MAX = 1023;

rmt_data_t servoThrottleRmt[2];
rmt_data_t servoBrakeRmt[2];
rmt_data_t servoGearRmt[2];
rmt_data_t btsRpwmRmt[2];
rmt_data_t btsLpwmRmt[2];
bool servoRmtOkThrottle = false;
bool servoRmtOkBrake = false;
bool servoRmtOkGear = false;
bool btsRmtOkRpwm = false;
bool btsRmtOkLpwm = false;

uint16_t currentServoThrottleUs = 1500;
uint16_t currentServoBrakeUs = 1500;
uint16_t currentServoGearUs = 1500;
float currentThrottleCmd01 = 0.0f;
float currentBrakeCmd01 = 0.0f;

// ===================== WEB =====================

static const char *AP_SSID = "QuadRC";
static const char *AP_PASS = "";       // порожній пароль = відкрита точка доступу
static const char *FW_NAME = "QuadRC Controller";
static const char *FW_VERSION = "v1.10.8 UA";
static const char *FW_BUILD_DATE = __DATE__;
static const char *FW_BUILD_TIME = __TIME__;
static const byte DNS_PORT = 53;

static const uint32_t MAIN_WDT_TIMEOUT_MS = 2000;
static const uint32_t HEARTBEAT_TIMEOUT_MS = 2000;
static const uint32_t HEARTBEAT_TIMER_PERIOD_US = 250000; // 250 ms

IPAddress apIP(192, 168, 4, 1);
DNSServer dnsServer;
WebServer server(80);
Preferences prefs;
String importSettingsBuffer;

// ===================== LOG BUFFER =====================

static const size_t LOG_BUFFER_SIZE = 12288;
String logBuffer;
String lastResetReasonText;
uint32_t bootMs = 0;

static const uint32_t RTC_SNAPSHOT_MAGIC = 0x51524348; // QRCH

struct RtcSnapshot {
  uint32_t magic;
  uint32_t bootCounter;
  uint32_t heartbeatRebootCounter;
  uint32_t lastSnapshotMs;
  uint32_t lastLoopBeatMs;
  uint32_t lastGoodRcAgeMs;

  uint16_t ch3;
  uint16_t ch4;
  uint16_t ch10;
  uint16_t servoThrottleUs;
  uint16_t servoBrakeUs;
  uint16_t servoGearUs;
  uint16_t steerAdc;
  uint16_t steerTargetAdc;

  uint8_t safeMode;
  uint8_t armed;
  uint8_t stopActive;
  uint8_t channelFailsafeActive;
  int16_t channelFailsafeTripChannel;
  uint16_t channelFailsafeTripValue;

  uint32_t crsfGoodPackets;
  uint32_t crsfCrcFails;
  uint32_t crsfBadFrames;

  uint32_t lastResetReasonRaw;
  uint32_t lastForcedHeartbeatMs;
};

RTC_DATA_ATTR RtcSnapshot rtcSnap;
volatile int64_t lastLoopBeatUs = 0;
esp_timer_handle_t heartbeatTimer = nullptr;
volatile bool otaInProgress = false;


String resetReasonToString(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_UNKNOWN:   return "UNKNOWN";
    case ESP_RST_POWERON:   return "POWERON";
    case ESP_RST_EXT:       return "EXT";
    case ESP_RST_SW:        return "SW";
    case ESP_RST_PANIC:     return "PANIC";
    case ESP_RST_INT_WDT:   return "INT_WDT";
    case ESP_RST_TASK_WDT:  return "TASK_WDT";
    case ESP_RST_WDT:       return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";
    case ESP_RST_SDIO:      return "SDIO";
    default:                return "OTHER(" + String((int)r) + ")";
  }
}

void appendLogLine(const String &line) {
  String prefix = "[" + String(millis()) + " ms] ";
  logBuffer += prefix + line + "\n";
  if (logBuffer.length() > LOG_BUFFER_SIZE) {
    size_t cut = logBuffer.length() - LOG_BUFFER_SIZE;
    size_t nl = logBuffer.indexOf('\n', cut);
    if (nl >= 0) logBuffer.remove(0, nl + 1);
    else logBuffer.remove(0, cut);
  }
}

void logf(const char *fmt, ...) {
  char buf[220];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  appendLogLine(String(buf));
}

void setupMainWdt() {
  esp_task_wdt_config_t twdt_config = {};
  twdt_config.timeout_ms = MAIN_WDT_TIMEOUT_MS;
  twdt_config.idle_core_mask = 0;
  twdt_config.trigger_panic = true;

  esp_err_t err = esp_task_wdt_init(&twdt_config);
  if (err == ESP_ERR_INVALID_STATE) {
    err = esp_task_wdt_reconfigure(&twdt_config);
  }

  if (err == ESP_OK) {
    esp_err_t addErr = esp_task_wdt_add(NULL);
    if (addErr == ESP_OK || addErr == ESP_ERR_INVALID_STATE) {
      appendLogLine("Main WDT armed: 2000 ms");
    } else {
      logf("Main WDT add failed: %d", (int)addErr);
    }
  } else {
    logf("Main WDT init failed: %d", (int)err);
  }
}

inline void feedMainWdt() {
  esp_task_wdt_reset();
}

inline void markMainLoopAlive() {
  lastLoopBeatUs = esp_timer_get_time();
}

void initRtcSnapshotOnBoot() {
  if (rtcSnap.magic != RTC_SNAPSHOT_MAGIC) {
    memset(&rtcSnap, 0, sizeof(rtcSnap));
    rtcSnap.magic = RTC_SNAPSHOT_MAGIC;
  }
  rtcSnap.bootCounter++;
  rtcSnap.lastResetReasonRaw = (uint32_t)esp_reset_reason();
}

void heartbeatTimerCallback(void *arg) {
  (void)arg;
  int64_t nowUs = esp_timer_get_time();
  int64_t lastUs = lastLoopBeatUs;

  if (lastUs <= 0) return;
  if (otaInProgress) return;

  if ((nowUs - lastUs) > ((int64_t)HEARTBEAT_TIMEOUT_MS * 1000LL)) {
    rtcSnap.magic = RTC_SNAPSHOT_MAGIC;
    rtcSnap.heartbeatRebootCounter++;
    rtcSnap.lastForcedHeartbeatMs = (uint32_t)(nowUs / 1000LL);
    esp_restart();
  }
}

void setupHeartbeatTimer() {
  markMainLoopAlive();

  esp_timer_create_args_t timerArgs = {};
  timerArgs.callback = &heartbeatTimerCallback;
  timerArgs.arg = nullptr;
  timerArgs.dispatch_method = ESP_TIMER_TASK;
  timerArgs.name = "main_loop_hb";

  esp_err_t err = esp_timer_create(&timerArgs, &heartbeatTimer);
  if (err == ESP_OK) {
    err = esp_timer_start_periodic(heartbeatTimer, HEARTBEAT_TIMER_PERIOD_US);
  }

  if (err == ESP_OK) {
    appendLogLine("Heartbeat timer armed: 2000 ms");
  } else {
    logf("Heartbeat timer failed: %d", (int)err);
  }
}



// ===================== CRSF =====================

HardwareSerial CRSFSerial(2);

static const uint8_t CRSF_FRAMETYPE_RC_CHANNELS_PACKED = 0x16;

uint8_t crc8_dvb_s2(uint8_t crc, uint8_t a) {
  crc ^= a;
  for (uint8_t i = 0; i < 8; i++) {
    crc = (crc & 0x80) ? (crc << 1) ^ 0xD5 : (crc << 1);
  }
  return crc;
}

class CrsfReceiver {
public:
  uint16_t us[16];
  uint16_t raw[16];
  uint32_t lastRcMs = 0;
  uint32_t goodPackets = 0;
  uint32_t crcFails = 0;
  uint32_t badFrames = 0;

  void begin() {
    for (int i = 0; i < 16; i++) {
      us[i] = 1500;
      raw[i] = 992;
    }
    CRSFSerial.begin(420000, SERIAL_8N1, CRSF_RX_PIN, CRSF_TX_PIN);
  }

  void update() {
    while (CRSFSerial.available()) {
      feed((uint8_t)CRSFSerial.read());
    }
  }

  bool connected(uint32_t timeoutMs = 300) const {
    return (millis() - lastRcMs) <= timeoutMs;
  }

private:
  uint8_t frame[64];
  uint8_t idx = 0;
  uint8_t expected = 0;

  void feed(uint8_t b) {
    if (idx == 0) {
      // Типові адреси CRSF: 0xC8 FC, 0xEA RC TX, 0xEC RX тощо.
      if (b != 0xC8 && b != 0xEA && b != 0xEC && b != 0xEE && b != 0xC2) return;
      frame[idx++] = b;
      return;
    }

    if (idx == 1) {
      if (b < 2 || b > 62) {
        idx = 0;
        badFrames++;
        return;
      }
      frame[idx++] = b;
      expected = b + 2; // адреса + довжина + байти кадру
      return;
    }

    frame[idx++] = b;

    if (idx >= expected) {
      parseFrame();
      idx = 0;
      expected = 0;
    }

    if (idx >= sizeof(frame)) {
      idx = 0;
      expected = 0;
      badFrames++;
    }
  }

  void parseFrame() {
    const uint8_t len = frame[1];
    const uint8_t type = frame[2];
    const uint8_t crcIn = frame[expected - 1];

    uint8_t crc = 0;
    // CRC рахується по типу + payload, без адреси/довжини і без байта CRC
    for (uint8_t i = 2; i < expected - 1; i++) {
      crc = crc8_dvb_s2(crc, frame[i]);
    }

    if (crc != crcIn) {
      crcFails++;
      return;
    }

    if (type == CRSF_FRAMETYPE_RC_CHANNELS_PACKED && len >= 24) {
      unpackRcChannels(&frame[3]);
      goodPackets++;
      lastRcMs = millis();
    }
  }

  void unpackRcChannels(const uint8_t *p) {
    uint32_t bitbuf = 0;
    uint8_t bits = 0;
    uint8_t byteIndex = 0;

    for (uint8_t ch = 0; ch < 16; ch++) {
      while (bits < 11) {
        bitbuf |= ((uint32_t)p[byteIndex++]) << bits;
        bits += 8;
      }

      uint16_t v = bitbuf & 0x07FF;
      bitbuf >>= 11;
      bits -= 11;

      raw[ch] = v;

      // Типове перетворення CRSF/ELRS: raw 172..1811 ~= 988..2012 мкс
      int32_t pwm = ((int32_t)v - 992) * 5 / 8 + 1500;
      us[ch] = constrain(pwm, 800, 2200);
    }
  }
};

CrsfReceiver crsf;

// ===================== SETTINGS =====================
#define SERVO_INPUT_MODE_FULL_RANGE 0
#define SERVO_INPUT_MODE_CENTER_TO_EDGE 1
#define SERVO_INPUT_MODE_ONE_SIDED_MIN_TO_MAX 2


struct ChannelMap {
  uint8_t ch;          // 1..16
  bool invert;
  uint16_t minUs;
  uint16_t centerUs;
  uint16_t maxUs;
  uint16_t deadbandUs;
};

struct ServoCal {
  uint16_t minUs;
  uint16_t centerUs;
  uint16_t maxUs;
};

struct ChannelFailsafe {
  bool enabled;
  bool triggerBelow;
  uint16_t thresholdUs;
};

struct Settings {
  uint32_t magic;
  uint16_t version;

  ChannelMap steering;
  ChannelMap throttle;
  ChannelMap brake;
  ChannelMap gear;
  ChannelMap arm;
  ChannelMap stop;
  ChannelMap ignition;
  ChannelMap starter;
  ChannelMap light;

  bool relayIgnitionActiveLow;
  bool relayStarterActiveLow;
  bool relayLightActiveLow;

  uint8_t throttleInputMode;
  uint8_t brakeInputMode;
  uint8_t gearInputMode;
  ChannelFailsafe channelFailsafe[16];

  ServoCal servoThrottle;
  ServoCal servoBrake;
  ServoCal servoGear;

  uint16_t failsafeThrottleUs;
  uint16_t failsafeBrakeUs;
  uint16_t failsafeGearUs;

  uint16_t steerHallLeft;
  uint16_t steerHallCenter;
  uint16_t steerHallRight;
  uint16_t steerDeadbandAdc;
  uint16_t steerKp_x100;       // 100 = 1.00
  uint8_t steerMinDutyPct;
  uint8_t steerMaxDutyPct;
  bool steerActuatorInvert;

  uint16_t speedPulsesPerRev;
  uint16_t wheelCircumferenceMm;
};

// Явні прототипи для захисту від автогенерації прототипів в Arduino IDE 1.8.x.
ChannelMap makeMap(uint8_t ch, bool inv, uint16_t mn, uint16_t ce, uint16_t mx, uint16_t db);
ServoCal makeServo(uint16_t mn, uint16_t ce, uint16_t mx);
uint16_t readMappedUs(const ChannelMap &m);
float normalizeSigned(const ChannelMap &m);
float normalizePositive(const ChannelMap &m);
float normalizeFullRange(const ChannelMap &m);
float normalizeCenterToEdge(const ChannelMap &m);
float normalizeOneSidedMinToMax(const ChannelMap &m);
bool readSwitchHigh(const ChannelMap &m);
int8_t readThreePosition(const ChannelMap &m);
uint16_t mapServoViaCenter(const ServoCal &s, float x01);
uint16_t mapServoFromCenter(const ServoCal &s, float x01);
uint16_t mapServoMinToMax(const ServoCal &s, float x01);
uint16_t gearToServoUsByMode(int8_t gear);
void addMapBlock(String &h, const String &title, const String &prefix, const ChannelMap &m);
void addServoBlock(String &h, const String &title, const String &prefix, const ServoCal &s);
void readMapArgs(const String &p, ChannelMap &m);
void readServoArgs(const String &p, ServoCal &s);
void addRelayLevelSelect(String &h, const String &name, bool activeLow);
void addServoModeSelect(String &h, const String &name, uint8_t mode);
void addFailsafeDirSelect(String &h, const String &name, bool triggerBelow);
void addChannelFailsafeBlock(String &h, int ch, const ChannelFailsafe &fs);
void setRelay(uint8_t pin, bool activeLow, bool on);
void allRelaysOff();
void starterRelayOff();
void updateRelays(bool crsfOkNow);
bool evaluateChannelFailsafe(int &tripChannel, uint16_t &tripValue);
float adcToSteerPct(uint16_t adc);
void initRtcSnapshotOnBoot();
void updateRtcSnapshot();
void setupHeartbeatTimer();
String getRtcSnapshotText();
void updateBatteryMonitor();
void setLowBatteryRelay(bool on);
void loadBatteryCalibration();
void saveBatteryCalibration();
void handleBatteryCalSave();
void addKV(String &s, const String &key, const String &value);
void addMapKV(String &s, const String &p, const ChannelMap &m);
void addServoKV(String &s, const String &p, const ServoCal &v);
String serializeSettingsText();
bool findKV(const String &txt, const String &key, String &value);
bool getIntKV(const String &txt, const String &key, int &out, int minv, int maxv);
bool getBoolKV(const String &txt, const String &key, bool &out);
void readMapKV(const String &txt, const String &p, ChannelMap &m);
void readServoKV(const String &txt, const String &p, ServoCal &s);
bool applySettingsText(const String &txt, String &err);
void handleExportSettings();
void handleImportSettingsFinish();
void handleImportSettingsUpload();

Settings cfg;

static const uint32_t CFG_MAGIC = 0x51524331; // "QRC1"
static const uint16_t CFG_VERSION = 5;

ChannelMap makeMap(uint8_t ch, bool inv, uint16_t mn, uint16_t ce, uint16_t mx, uint16_t db) {
  ChannelMap m;
  m.ch = ch;
  m.invert = inv;
  m.minUs = mn;
  m.centerUs = ce;
  m.maxUs = mx;
  m.deadbandUs = db;
  return m;
}

ServoCal makeServo(uint16_t mn, uint16_t ce, uint16_t mx) {
  ServoCal s;
  s.minUs = mn;
  s.centerUs = ce;
  s.maxUs = mx;
  return s;
}

void setDefaults() {
  cfg.magic = CFG_MAGIC;
  cfg.version = CFG_VERSION;

  cfg.steering = makeMap(4, false, 988, 1500, 2012, 20);
  cfg.throttle = makeMap(3, false, 988, 1500, 2012, 20);
  cfg.brake    = makeMap(10, false, 988, 1500, 2012, 20);
  cfg.gear     = makeMap(8, false, 988, 1500, 2012, 120);
  cfg.arm      = makeMap(5, false, 988, 1500, 2012, 120);
  cfg.stop     = makeMap(6, false, 988, 1500, 2012, 120);
  cfg.ignition = makeMap(7, false, 988, 1500, 2012, 120);
  cfg.starter  = makeMap(9, false, 988, 1500, 2012, 120);
  cfg.light    = makeMap(11, false, 988, 1500, 2012, 120);

  // Більшість готових релейних модулів — active LOW.
  cfg.relayIgnitionActiveLow = true;
  cfg.relayStarterActiveLow = true;
  cfg.relayLightActiveLow = true;

  cfg.throttleInputMode = SERVO_INPUT_MODE_FULL_RANGE;
  cfg.brakeInputMode = SERVO_INPUT_MODE_FULL_RANGE;
  cfg.gearInputMode = SERVO_INPUT_MODE_FULL_RANGE;

  for (int i = 0; i < 16; i++) {
    cfg.channelFailsafe[i].enabled = false;
    cfg.channelFailsafe[i].triggerBelow = true;
    cfg.channelFailsafe[i].thresholdUs = 950;
  }

  cfg.servoThrottle = makeServo(500, 1500, 2500);
  cfg.servoBrake    = makeServo(500, 1500, 2500);
  cfg.servoGear     = makeServo(500, 1500, 2500);

  cfg.failsafeThrottleUs = cfg.servoThrottle.minUs;
  cfg.failsafeBrakeUs    = cfg.servoBrake.maxUs;
  cfg.failsafeGearUs     = cfg.servoGear.centerUs;

  cfg.steerHallLeft = 900;
  cfg.steerHallCenter = 2048;
  cfg.steerHallRight = 3200;
  cfg.steerDeadbandAdc = 35;
  cfg.steerKp_x100 = 80;
  cfg.steerMinDutyPct = 18;
  cfg.steerMaxDutyPct = 80;
  cfg.steerActuatorInvert = false;

  cfg.speedPulsesPerRev = 1;
  cfg.wheelCircumferenceMm = 1400;
}

void loadSettings() {
  setDefaults();

  prefs.begin("quadrc", true);
  size_t len = prefs.getBytesLength("cfg");
  if (len == sizeof(Settings)) {
    Settings temp;
    prefs.getBytes("cfg", &temp, sizeof(Settings));
    if (temp.magic == CFG_MAGIC && temp.version == CFG_VERSION) {
      cfg = temp;
    }
  }
  prefs.end();
}

void saveSettings() {
  cfg.magic = CFG_MAGIC;
  cfg.version = CFG_VERSION;
  prefs.begin("quadrc", false);
  prefs.putBytes("cfg", &cfg, sizeof(Settings));
  prefs.end();
}

// ===================== RMT HELPERS =====================

void fillServoRmtFrame(rmt_data_t *buf, uint16_t us) {
  us = constrain(us, SERVO_US_MIN_LIMIT, SERVO_US_MAX_LIMIT);
  uint16_t lowUs = SERVO_FRAME_US - us;

  buf[0].duration0 = us;
  buf[0].level0 = 1;
  buf[0].duration1 = lowUs;
  buf[0].level1 = 0;

  // Для rmtWriteLooping потрібен нульовий елемент наприкінці.
  buf[1].val = 0;
}

bool initServoRmtPin(int pin, rmt_data_t *buf, uint16_t startUs) {
  if (!rmtInit(pin, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, SERVO_RMT_TICK_HZ)) {
    return false;
  }
  rmtSetEOT(pin, 0);
  fillServoRmtFrame(buf, startUs);
  return rmtWriteLooping(pin, buf, 2);
}

void fillBtsRmtFrame(rmt_data_t *buf, uint16_t duty1023) {
  duty1023 = constrain(duty1023, 0, BTS_DUTY_MAX);

  if (duty1023 == 0) {
    buf[0].duration0 = 1;
    buf[0].level0 = 0;
    buf[0].duration1 = BTS_PERIOD_TICKS - 1;
    buf[0].level1 = 0;
    buf[1].val = 0;
    return;
  }

  if (duty1023 >= BTS_DUTY_MAX) {
    buf[0].duration0 = BTS_PERIOD_TICKS - 1;
    buf[0].level0 = 1;
    buf[0].duration1 = 1;
    buf[0].level1 = 0;
    buf[1].val = 0;
    return;
  }

  uint16_t highTicks = (uint32_t)duty1023 * BTS_PERIOD_TICKS / BTS_DUTY_MAX;
  highTicks = constrain(highTicks, (uint16_t)1, (uint16_t)(BTS_PERIOD_TICKS - 1));
  uint16_t lowTicks = BTS_PERIOD_TICKS - highTicks;

  buf[0].duration0 = highTicks;
  buf[0].level0 = 1;
  buf[0].duration1 = lowTicks;
  buf[0].level1 = 0;
  buf[1].val = 0;
}

bool initBtsRmtPin(int pin, rmt_data_t *buf) {
  if (!rmtInit(pin, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, BTS_RMT_TICK_HZ)) {
    return false;
  }
  rmtSetEOT(pin, 0);
  fillBtsRmtFrame(buf, 0);
  return rmtWriteLooping(pin, buf, 2);
}

void writeBtsDutyRmt(int pin, rmt_data_t *buf, uint16_t duty1023) {
  fillBtsRmtFrame(buf, duty1023);
  rmtWriteLooping(pin, NULL, 0);
  rmtWriteLooping(pin, buf, 2);
}

void writeServoUs(uint8_t channel, uint16_t us) {
  us = constrain(us, SERVO_US_MIN_LIMIT, SERVO_US_MAX_LIMIT);

  if (channel == CH_SERVO_THROTTLE) {
    currentServoThrottleUs = us;
    fillServoRmtFrame(servoThrottleRmt, us);
    if (servoRmtOkThrottle) rmtWriteLooping(SERVO_THROTTLE_PIN, servoThrottleRmt, 2);
  } else if (channel == CH_SERVO_BRAKE) {
    currentServoBrakeUs = us;
    fillServoRmtFrame(servoBrakeRmt, us);
    if (servoRmtOkBrake) rmtWriteLooping(SERVO_BRAKE_PIN, servoBrakeRmt, 2);
  } else if (channel == CH_SERVO_GEAR) {
    currentServoGearUs = us;
    fillServoRmtFrame(servoGearRmt, us);
    if (servoRmtOkGear) rmtWriteLooping(SERVO_GEAR_PIN, servoGearRmt, 2);
  }
}

// ===================== CHANNEL LOGIC =====================

uint16_t readMappedUs(const ChannelMap &m) {
  uint8_t idx = constrain((int)m.ch, 1, 16) - 1;
  return crsf.us[idx];
}

float normalizeSigned(const ChannelMap &m) {
  int v = readMappedUs(m);
  int c = m.centerUs;
  int db = m.deadbandUs;

  float out = 0.0f;
  if (v > c + db) {
    out = (float)(v - c - db) / (float)max(1, (int)m.maxUs - c - db);
  } else if (v < c - db) {
    out = -(float)(c - db - v) / (float)max(1, c - (int)m.minUs - db);
  } else {
    out = 0.0f;
  }

  out = constrain(out, -1.0f, 1.0f);
  if (m.invert) out = -out;
  return out;
}

float normalizePositive(const ChannelMap &m) {
  float s = normalizeSigned(m);
  float out = (s + 1.0f) * 0.5f;
  if (out < 0.03f) out = 0.0f;
  if (out > 0.97f) out = 1.0f;
  return constrain(out, 0.0f, 1.0f);
}

float normalizeFullRange(const ChannelMap &m) {
  int v = readMappedUs(m);
  float denom = max(1, (int)m.maxUs - (int)m.minUs);
  float out = ((float)v - (float)m.minUs) / denom;
  out = constrain(out, 0.0f, 1.0f);
  if (m.invert) out = 1.0f - out;
  if (out < 0.01f) out = 0.0f;
  if (out > 0.99f) out = 1.0f;
  return out;
}

float normalizeCenterToEdge(const ChannelMap &m) {
  int v = readMappedUs(m);
  int c = m.centerUs;
  int db = m.deadbandUs;

  float out = 0.0f;

  if (!m.invert) {
    if (v <= c + db) return 0.0f;
    out = (float)(v - c - db) / (float)max(1, (int)m.maxUs - c - db);
  } else {
    if (v >= c - db) return 0.0f;
    out = (float)(c - db - v) / (float)max(1, c - (int)m.minUs - db);
  }

  out = constrain(out, 0.0f, 1.0f);
  if (out < 0.01f) out = 0.0f;
  if (out > 0.99f) out = 1.0f;
  return out;
}

float normalizeOneSidedMinToMax(const ChannelMap &m) {
  int v = readMappedUs(m);
  int db = m.deadbandUs;

  float out = 0.0f;

  if (!m.invert) {
    int start = (int)m.minUs + db;
    if (v <= start) return 0.0f;
    out = (float)(v - start) / (float)max(1, (int)m.maxUs - start);
  } else {
    int start = (int)m.maxUs - db;
    if (v >= start) return 0.0f;
    out = (float)(start - v) / (float)max(1, start - (int)m.minUs);
  }

  out = constrain(out, 0.0f, 1.0f);
  if (out < 0.01f) out = 0.0f;
  if (out > 0.99f) out = 1.0f;
  return out;
}

bool readSwitchHigh(const ChannelMap &m) {
  return normalizeSigned(m) > 0.45f;
}

int8_t readThreePosition(const ChannelMap &m) {
  float s = normalizeSigned(m);
  if (s > 0.45f) return 1;
  if (s < -0.45f) return -1;
  return 0;
}

uint16_t mapServoViaCenter(const ServoCal &s, float x01) {
  x01 = constrain(x01, 0.0f, 1.0f);

  if (x01 <= 0.5f) {
    float k = x01 * 2.0f;
    return (uint16_t)((float)s.minUs + ((float)s.centerUs - (float)s.minUs) * k);
  }

  float k = (x01 - 0.5f) * 2.0f;
  return (uint16_t)((float)s.centerUs + ((float)s.maxUs - (float)s.centerUs) * k);
}

uint16_t mapServoFromCenter(const ServoCal &s, float x01) {
  x01 = constrain(x01, 0.0f, 1.0f);
  return (uint16_t)((float)s.centerUs + ((float)s.maxUs - (float)s.centerUs) * x01);
}

uint16_t mapServoMinToMax(const ServoCal &s, float x01) {
  x01 = constrain(x01, 0.0f, 1.0f);
  return (uint16_t)((float)s.minUs + ((float)s.maxUs - (float)s.minUs) * x01);
}

uint16_t gearToServoUsByMode(int8_t gear) {
  // Для сервоприводу передачі поточна логіка залишається трипозиційною F/N/R.
  // Окреме налаштування режиму збережено для кожного сервоприводу окремо.
  // При F/N/R фактичне відпрацювання все одно: min / center / max.
  (void)cfg.gearInputMode;
  return gearToServoUs(gear);
}

uint16_t gearToServoUs(int8_t gear) {
  if (gear < 0) return cfg.servoGear.minUs;
  if (gear > 0) return cfg.servoGear.maxUs;
  return cfg.servoGear.centerUs;
}

// ===================== STEERING ACTUATOR =====================

void btsStop() {
  if (btsRmtOkRpwm) writeBtsDutyRmt(BTS_RPWM_PIN, btsRpwmRmt, 0);
  if (btsRmtOkLpwm) writeBtsDutyRmt(BTS_LPWM_PIN, btsLpwmRmt, 0);
}

void btsDrive(int16_t signedDuty) {
  signedDuty = constrain(signedDuty, -(int16_t)BTS_DUTY_MAX, (int16_t)BTS_DUTY_MAX);

  if (cfg.steerActuatorInvert) signedDuty = -signedDuty;

  if (signedDuty > 0) {
    if (btsRmtOkRpwm) writeBtsDutyRmt(BTS_RPWM_PIN, btsRpwmRmt, signedDuty);
    if (btsRmtOkLpwm) writeBtsDutyRmt(BTS_LPWM_PIN, btsLpwmRmt, 0);
  } else if (signedDuty < 0) {
    if (btsRmtOkRpwm) writeBtsDutyRmt(BTS_RPWM_PIN, btsRpwmRmt, 0);
    if (btsRmtOkLpwm) writeBtsDutyRmt(BTS_LPWM_PIN, btsLpwmRmt, (uint16_t)(-signedDuty));
  } else {
    btsStop();
  }
}

uint16_t steeringTargetAdc(float steerCmd) {
  steerCmd = constrain(steerCmd, -1.0f, 1.0f);
  if (steerCmd < 0) {
    return (uint16_t)((float)cfg.steerHallCenter + steerCmd * (float)(cfg.steerHallCenter - cfg.steerHallLeft));
  }
  return (uint16_t)((float)cfg.steerHallCenter + steerCmd * (float)(cfg.steerHallRight - cfg.steerHallCenter));
}

void controlSteering(bool enabled, float steerCmd) {
  if (!enabled) {
    btsStop();
    return;
  }

  uint16_t pos = analogRead(STEER_HALL_PIN);
  uint16_t target = steeringTargetAdc(steerCmd);
  int32_t err = (int32_t)target - (int32_t)pos;

  if (abs(err) <= cfg.steerDeadbandAdc) {
    btsStop();
    return;
  }

  uint16_t minDuty = (uint32_t)BTS_DUTY_MAX * cfg.steerMinDutyPct / 100;
  uint16_t maxDuty = (uint32_t)BTS_DUTY_MAX * cfg.steerMaxDutyPct / 100;

  uint32_t duty = (uint32_t)abs(err) * cfg.steerKp_x100 / 100;
  duty = constrain(duty, (uint32_t)minDuty, (uint32_t)maxDuty);

  btsDrive(err > 0 ? duty : -((int32_t)duty));
}

// ===================== SPEEDOMETER =====================

volatile uint32_t speedPulses = 0;
uint32_t lastSpeedCalcMs = 0;
uint32_t lastSpeedPulses = 0;
float speedHz = 0.0f;
float speedKmh = 0.0f;

uint32_t lastBatteryCalcMs = 0;
float batteryAdcVoltage = 0.0f;
float batteryVoltageRaw = 0.0f;
float batteryVoltage = 0.0f;
bool batteryLow = false;
float batteryCalFactor = 1.0f;

#if SPEED_SENSOR_ENABLED
void IRAM_ATTR speedISR() {
  speedPulses++;
}
#endif


void setLowBatteryRelay(bool on) {
  digitalWrite(LOW_BATTERY_RELAY_PIN, LOW_BATTERY_RELAY_ACTIVE_LOW ? !on : on);
}

void loadBatteryCalibration() {
  prefs.begin("quadrc", true);
  batteryCalFactor = prefs.getFloat("batCal", 1.0f);
  prefs.end();

  if (!isfinite(batteryCalFactor) || batteryCalFactor < 0.50f || batteryCalFactor > 1.50f) {
    batteryCalFactor = 1.0f;
  }
}

void saveBatteryCalibration() {
  prefs.begin("quadrc", false);
  prefs.putFloat("batCal", batteryCalFactor);
  prefs.end();
}

void updateBatteryMonitor() {
  uint32_t now = millis();
  if (now - lastBatteryCalcMs < 200) return;
  lastBatteryCalcMs = now;

  uint32_t sum = 0;
  const uint8_t samples = 16;
  for (uint8_t i = 0; i < samples; i++) {
    sum += analogRead(BATTERY_ADC_PIN);
  }

  float adcRaw = (float)sum / (float)samples;
  batteryAdcVoltage = adcRaw * BATTERY_ADC_REF_V / 4095.0f;
  batteryVoltageRaw = batteryAdcVoltage * BATTERY_DIVIDER_K;
  batteryVoltage = batteryVoltageRaw * batteryCalFactor;

  batteryLow = batteryVoltage > 1.0f && batteryVoltage < BATTERY_LOW_THRESHOLD_V;
  setLowBatteryRelay(batteryLow);
}

void updateSpeedometer() {
#if SPEED_SENSOR_ENABLED
  uint32_t now = millis();
  if (now - lastSpeedCalcMs < 500) return;

  noInterrupts();
  uint32_t p = speedPulses;
  interrupts();

  uint32_t dt = now - lastSpeedCalcMs;
  uint32_t dp = p - lastSpeedPulses;

  lastSpeedCalcMs = now;
  lastSpeedPulses = p;

  speedHz = (dt > 0) ? ((float)dp * 1000.0f / (float)dt) : 0.0f;

  float pulsesPerRev = max(1, (int)cfg.speedPulsesPerRev);
  float rps = speedHz / pulsesPerRev;
  speedKmh = rps * ((float)cfg.wheelCircumferenceMm / 1000.0f) * 3.6f;
#else
  speedHz = 0.0f;
  speedKmh = 0.0f;
#endif
}

// ===================== MAIN CONTROL =====================

uint32_t lastControlMs = 0;
bool safeMode = true;
bool armed = false;
bool stopActive = false;
bool channelFailsafeActive = false;
int channelFailsafeTripChannel = -1;
uint16_t channelFailsafeTripValue = 0;
bool ignitionRelayOn = false;
bool starterRelayOn = false;
bool lightRelayOn = false;
bool prevCrsfConnected = false;
bool prevSafeMode = true;
bool prevArmed = false;
bool prevStopActive = false;
uint32_t lastHeartbeatLogMs = 0;


void updateRtcSnapshot() {
  rtcSnap.magic = RTC_SNAPSHOT_MAGIC;
  rtcSnap.lastSnapshotMs = millis();
  rtcSnap.lastLoopBeatMs = (uint32_t)(lastLoopBeatUs / 1000);
  rtcSnap.lastGoodRcAgeMs = millis() - crsf.lastRcMs;

  rtcSnap.ch3 = crsf.us[2];
  rtcSnap.ch4 = crsf.us[3];
  rtcSnap.ch10 = crsf.us[9];

  rtcSnap.servoThrottleUs = currentServoThrottleUs;
  rtcSnap.servoBrakeUs = currentServoBrakeUs;
  rtcSnap.servoGearUs = currentServoGearUs;

  rtcSnap.steerAdc = analogRead(STEER_HALL_PIN);
  rtcSnap.steerTargetAdc = steeringTargetAdc(normalizeSigned(cfg.steering));

  rtcSnap.safeMode = safeMode;
  rtcSnap.armed = armed;
  rtcSnap.stopActive = stopActive;
  rtcSnap.channelFailsafeActive = channelFailsafeActive;
  rtcSnap.channelFailsafeTripChannel = channelFailsafeTripChannel;
  rtcSnap.channelFailsafeTripValue = channelFailsafeTripValue;

  rtcSnap.crsfGoodPackets = crsf.goodPackets;
  rtcSnap.crsfCrcFails = crsf.crcFails;
  rtcSnap.crsfBadFrames = crsf.badFrames;
}

String getRtcSnapshotText() {
  String s;
  s.reserve(900);

  if (rtcSnap.magic != RTC_SNAPSHOT_MAGIC) {
    return "RTC snapshot: empty\n";
  }

  s += "RTC snapshot:\n";
  s += "  bootCounter=" + String(rtcSnap.bootCounter) + "\n";
  s += "  heartbeatRebootCounter=" + String(rtcSnap.heartbeatRebootCounter) + "\n";
  s += "  lastSnapshotMs=" + String(rtcSnap.lastSnapshotMs) + "\n";
  s += "  lastLoopBeatMs=" + String(rtcSnap.lastLoopBeatMs) + "\n";
  s += "  lastGoodRcAgeMs=" + String(rtcSnap.lastGoodRcAgeMs) + "\n";
  s += "  lastForcedHeartbeatMs=" + String(rtcSnap.lastForcedHeartbeatMs) + "\n";
  s += "  resetReasonRaw=" + String(rtcSnap.lastResetReasonRaw) + "\n";
  s += "  CH3/CH4/CH10=" + String(rtcSnap.ch3) + "/" + String(rtcSnap.ch4) + "/" + String(rtcSnap.ch10) + "\n";
  s += "  servo T/B/G=" + String(rtcSnap.servoThrottleUs) + "/" + String(rtcSnap.servoBrakeUs) + "/" + String(rtcSnap.servoGearUs) + "\n";
  s += "  steer adc/target=" + String(rtcSnap.steerAdc) + "/" + String(rtcSnap.steerTargetAdc) + "\n";
  s += "  safe/arm/stop/chFS=" + String(rtcSnap.safeMode) + "/" + String(rtcSnap.armed) + "/" + String(rtcSnap.stopActive) + "/" + String(rtcSnap.channelFailsafeActive) + "\n";
  s += "  chFS trip/value=" + String(rtcSnap.channelFailsafeTripChannel) + "/" + String(rtcSnap.channelFailsafeTripValue) + "\n";
  s += "  CRSF good/crc/bad=" + String(rtcSnap.crsfGoodPackets) + "/" + String(rtcSnap.crsfCrcFails) + "/" + String(rtcSnap.crsfBadFrames) + "\n";
  return s;
}



void setRelay(uint8_t pin, bool activeLow, bool on) {
  digitalWrite(pin, activeLow ? !on : on);
}

void allRelaysOff() {
  ignitionRelayOn = false;
  starterRelayOn = false;
  lightRelayOn = false;

  setRelay(RELAY_IGNITION_PIN, cfg.relayIgnitionActiveLow, false);
  setRelay(RELAY_STARTER_PIN, cfg.relayStarterActiveLow, false);
  setRelay(RELAY_LIGHT_PIN, cfg.relayLightActiveLow, false);
}

void starterRelayOff() {
  starterRelayOn = false;
  setRelay(RELAY_STARTER_PIN, cfg.relayStarterActiveLow, false);
  logf("STARTER OFF");
}


void updateRelays(bool crsfOkNow) {
  // Запалювання і стартер дозволені тільки при ARM і без STOP.
  ignitionRelayOn = crsfOkNow && armed && !stopActive && readSwitchHigh(cfg.ignition);

  // Стартер працює тільки поки утримується канал і тільки при увімкненому запалюванні.
  starterRelayOn = crsfOkNow && armed && !stopActive && ignitionRelayOn && readSwitchHigh(cfg.starter);

  // Світло вмикається окремим каналом, але при втраті CRSF вимикається.
  lightRelayOn = crsfOkNow && readSwitchHigh(cfg.light);

  setRelay(RELAY_IGNITION_PIN, cfg.relayIgnitionActiveLow, ignitionRelayOn);
  setRelay(RELAY_STARTER_PIN, cfg.relayStarterActiveLow, starterRelayOn);
  setRelay(RELAY_LIGHT_PIN, cfg.relayLightActiveLow, lightRelayOn);
}

bool evaluateChannelFailsafe(int &tripChannel, uint16_t &tripValue) {
  tripChannel = -1;
  tripValue = 0;

  for (int i = 0; i < 16; i++) {
    const ChannelFailsafe &fs = cfg.channelFailsafe[i];
    if (!fs.enabled) continue;

    uint16_t v = crsf.us[i];
    bool tripped = fs.triggerBelow ? (v < fs.thresholdUs) : (v > fs.thresholdUs);
    if (tripped) {
      tripChannel = i + 1;
      tripValue = v;
      return true;
    }
  }

  return false;
}

void applyFailsafeOutputs() {
  currentThrottleCmd01 = 0.0f;
  currentBrakeCmd01 = 0.0f;
  writeServoUs(CH_SERVO_THROTTLE, cfg.failsafeThrottleUs);
  writeServoUs(CH_SERVO_BRAKE, cfg.failsafeBrakeUs);
  writeServoUs(CH_SERVO_GEAR, cfg.failsafeGearUs);
  btsStop();

  // При failsafe завжди забороняємо стартер.
  // Замок запалювання і світло тут НЕ вимикаємо: при втраті CRSF вони залишаються в останньому стані.
  starterRelayOff();
}

void controlLoop() {
  uint32_t now = millis();
  if (now - lastControlMs < 20) return; // 50 Hz
  lastControlMs = now;

  bool crsfOk = crsf.connected(300);
  armed = crsfOk && readSwitchHigh(cfg.arm);
  stopActive = crsfOk && readSwitchHigh(cfg.stop);
  channelFailsafeActive = crsfOk && evaluateChannelFailsafe(channelFailsafeTripChannel, channelFailsafeTripValue);
  safeMode = (!crsfOk) || (!armed) || stopActive || channelFailsafeActive;
  if (crsfOk != prevCrsfConnected) {
    logf("CRSF %s", crsfOk ? "CONNECTED" : "LOST");
    prevCrsfConnected = crsfOk;
  }
  if (armed != prevArmed) {
    logf("ARM %s", armed ? "ON" : "OFF");
    prevArmed = armed;
  }
  if (stopActive != prevStopActive) {
    logf("STOP %s", stopActive ? "ON" : "OFF");
    prevStopActive = stopActive;
  }
  if (safeMode != prevSafeMode) {
    logf("SAFE %s (crsf=%d arm=%d stop=%d chfs=%d th=%.3f br=%.3f steer=%u)", safeMode ? "ON" : "OFF", crsfOk, armed, stopActive, channelFailsafeActive, currentThrottleCmd01, currentBrakeCmd01, analogRead(STEER_HALL_PIN));
    prevSafeMode = safeMode;
  }
  if (millis() - lastHeartbeatLogMs >= 1000) {
    lastHeartbeatLogMs = millis();
    logf("HB ch3=%u ch4=%u ch10=%u srvT=%u srvB=%u srvG=%u steer=%u target=%u safe=%d", crsf.us[2], crsf.us[3], crsf.us[9], currentServoThrottleUs, currentServoBrakeUs, currentServoGearUs, analogRead(STEER_HALL_PIN), steeringTargetAdc(normalizeSigned(cfg.steering)), safeMode);
  }

  if (!crsfOk) {
    channelFailsafeTripChannel = -1;
    channelFailsafeTripValue = 0;
    // Втрата CRSF: ходова частина переходить у failsafe, стартер OFF.
    // Замок запалювання і переднє світло залишаються в останньому стані.
    applyFailsafeOutputs();
    return;
  }

  if (channelFailsafeActive) {
    logf("CHANNEL FAILSAFE trip CH%d value=%u", channelFailsafeTripChannel, channelFailsafeTripValue);
    // Пороговий failsafe по одному з каналів: максимально безпечна реакція.
    applyFailsafeOutputs();
    allRelaysOff();
    return;
  }

  if (!armed || stopActive) {
    channelFailsafeTripChannel = -1;
    channelFailsafeTripValue = 0;
    // Свідоме вимкнення ARM або STOP: вимикаємо всі реле.
    applyFailsafeOutputs();
    allRelaysOff();
    return;
  }

  updateRelays(crsfOk);

  float throttle = (cfg.throttleInputMode == SERVO_INPUT_MODE_CENTER_TO_EDGE)
                     ? normalizeCenterToEdge(cfg.throttle)
                     : (cfg.throttleInputMode == SERVO_INPUT_MODE_ONE_SIDED_MIN_TO_MAX)
                         ? normalizeOneSidedMinToMax(cfg.throttle)
                         : normalizeFullRange(cfg.throttle);
  float brake = (cfg.brakeInputMode == SERVO_INPUT_MODE_CENTER_TO_EDGE)
                   ? normalizeCenterToEdge(cfg.brake)
                   : (cfg.brakeInputMode == SERVO_INPUT_MODE_ONE_SIDED_MIN_TO_MAX)
                       ? normalizeOneSidedMinToMax(cfg.brake)
                       : normalizeFullRange(cfg.brake);
  float steer = normalizeSigned(cfg.steering);
  int8_t gear = readThreePosition(cfg.gear);

  currentThrottleCmd01 = throttle;
  currentBrakeCmd01 = brake;

  uint16_t outThrottleUs = (cfg.throttleInputMode == SERVO_INPUT_MODE_CENTER_TO_EDGE)
                             ? mapServoFromCenter(cfg.servoThrottle, throttle)
                             : (cfg.throttleInputMode == SERVO_INPUT_MODE_ONE_SIDED_MIN_TO_MAX)
                                 ? mapServoMinToMax(cfg.servoThrottle, throttle)
                                 : mapServoViaCenter(cfg.servoThrottle, throttle);
  uint16_t outBrakeUs = (cfg.brakeInputMode == SERVO_INPUT_MODE_CENTER_TO_EDGE)
                          ? mapServoFromCenter(cfg.servoBrake, brake)
                          : (cfg.brakeInputMode == SERVO_INPUT_MODE_ONE_SIDED_MIN_TO_MAX)
                              ? mapServoMinToMax(cfg.servoBrake, brake)
                              : mapServoViaCenter(cfg.servoBrake, brake);

  writeServoUs(CH_SERVO_THROTTLE, outThrottleUs);
  writeServoUs(CH_SERVO_BRAKE, outBrakeUs);
  writeServoUs(CH_SERVO_GEAR, gearToServoUsByMode(gear));

  controlSteering(true, steer);
}

// ===================== WEB HELPERS =====================

String yn(bool v) {
  return v ? "1" : "0";
}

String sel(bool cond) {
  return cond ? " selected" : "";
}

void addNum(String &h, const String &name, int value, int minv = 0, int maxv = 4095) {
  h += "<input type='number' name='" + name + "' value='" + String(value) + "' min='" + String(minv) + "' max='" + String(maxv) + "'>";
}

void addChannelSelect(String &h, const String &name, uint8_t ch) {
  h += "<select name='" + name + "'>";
  for (int i = 1; i <= 16; i++) {
    h += "<option value='" + String(i) + "'" + sel(ch == i) + ">CH" + String(i) + "</option>";
  }
  h += "</select>";
}

void addBoolSelect(String &h, const String &name, bool value) {
  h += "<select name='" + name + "'>";
  h += "<option value='0'" + sel(!value) + ">норма</option>";
  h += "<option value='1'" + sel(value) + ">інверсія</option>";
  h += "</select>";
}

void addRelayLevelSelect(String &h, const String &name, bool activeLow) {
  h += "<select name='" + name + "'>";
  h += "<option value='0'" + sel(!activeLow) + ">активний HIGH</option>";
  h += "<option value='1'" + sel(activeLow) + ">активний LOW</option>";
  h += "</select>";
}

void addServoModeSelect(String &h, const String &name, uint8_t mode) {
  h += "<select name='" + name + "'>";
  h += "<option value='0'" + sel(mode == SERVO_INPUT_MODE_FULL_RANGE) + ">повний діапазон</option>";
  h += "<option value='1'" + sel(mode == SERVO_INPUT_MODE_CENTER_TO_EDGE) + ">від центру до краю</option>";
  h += "<option value='2'" + sel(mode == SERVO_INPUT_MODE_ONE_SIDED_MIN_TO_MAX) + ">односторонній min→max</option>";
  h += "</select>";
}

void addFailsafeDirSelect(String &h, const String &name, bool triggerBelow) {
  h += "<select name='" + name + "'>";
  h += "<option value='1'" + sel(triggerBelow) + ">менше порога</option>";
  h += "<option value='0'" + sel(!triggerBelow) + ">більше порога</option>";
  h += "</select>";
}

void addChannelFailsafeBlock(String &h, int ch, const ChannelFailsafe &fs) {
  h += "<fieldset><legend>CH" + String(ch) + "</legend>";
  h += "<label>Увімкнено "; addBoolSelect(h, "fs_en_" + String(ch), fs.enabled); h += "</label>";
  h += "<label>Умова "; addFailsafeDirSelect(h, "fs_dir_" + String(ch), fs.triggerBelow); h += "</label>";
  h += "<label>Поріг, мкс "; addNum(h, "fs_thr_" + String(ch), fs.thresholdUs, 800, 2200); h += "</label>";
  h += "</fieldset>";
}

void addMapBlock(String &h, const String &title, const String &prefix, const ChannelMap &m) {
  h += "<fieldset><legend>" + title + "</legend>";
  h += "<label>Канал "; addChannelSelect(h, prefix + "_ch", m.ch); h += "</label>";
  h += "<label>Логіка "; addBoolSelect(h, prefix + "_inv", m.invert); h += "</label>";
  h += "<label>min "; addNum(h, prefix + "_min", m.minUs, 800, 2200); h += "</label>";
  h += "<label>center "; addNum(h, prefix + "_center", m.centerUs, 800, 2200); h += "</label>";
  h += "<label>max "; addNum(h, prefix + "_max", m.maxUs, 800, 2200); h += "</label>";
  h += "<label>deadband "; addNum(h, prefix + "_db", m.deadbandUs, 0, 400); h += "</label>";
  h += "</fieldset>";
}

void addServoBlock(String &h, const String &title, const String &prefix, const ServoCal &s) {
  h += "<fieldset><legend>" + title + "</legend>";
  h += "<label>min us "; addNum(h, prefix + "_min", s.minUs, 500, 2500); h += "</label>";
  h += "<label>center us "; addNum(h, prefix + "_center", s.centerUs, 500, 2500); h += "</label>";
  h += "<label>max us "; addNum(h, prefix + "_max", s.maxUs, 500, 2500); h += "</label>";
  h += "</fieldset>";
}

String htmlPage() {
  String h;
  h.reserve(42000);

  h += "<!doctype html><html><head><meta charset='utf-8'>";
  h += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  h += "<title>QuadRC</title>";
  h += "<style>";
  h += "body{font-family:Arial,sans-serif;background:#111;color:#eee;margin:0;padding:14px}";
  h += "h1,h2{margin:10px 0}.card{background:#1d1d1d;border:1px solid #333;border-radius:12px;padding:12px;margin:10px 0}";
  h += "fieldset{border:1px solid #444;border-radius:10px;margin:8px 0;padding:10px}legend{color:#9fd}";
  h += "label{display:block;margin:7px 0}input,select,button{font-size:16px;padding:7px;border-radius:8px;border:1px solid #555;background:#222;color:#fff}";
  h += "input{width:110px}button{background:#274;border-color:#4a7;cursor:pointer}.danger{background:#722;border-color:#a44}";
  h += ".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(260px,1fr));gap:10px}";
  h += ".ok{color:#6f6}.bad{color:#f66}.mono{font-family:Consolas,monospace;white-space:pre-wrap}";
  h += ".gauge{position:relative;height:42px;background:#2a2a2a;border:1px solid #555;border-radius:12px;margin-top:8px;overflow:hidden}";
  h += ".gauge:before{content:'';position:absolute;left:50%;top:0;bottom:0;border-left:2px solid #888}";
  h += ".zone{position:absolute;left:5%;right:5%;top:18px;border-top:2px solid #555}";
  h += ".ptr{position:absolute;top:5px;width:4px;height:32px;background:#eee;border-radius:3px;left:50%;transition:left .12s linear}";
  h += ".target{position:absolute;top:12px;width:10px;height:18px;border:2px solid #9fd;border-radius:4px;left:50%;transition:left .12s linear}";
  h += ".filebtn{display:inline-block;font-size:16px;padding:9px 12px;border-radius:8px;border:1px solid #4a7;background:#274;color:#fff;cursor:pointer;margin-right:8px}";
  h += "#fwFile{display:none}.filename{display:inline-block;margin:8px 0;color:#9fd}";
  h += ".progress{width:100%;height:24px;background:#292929;border:1px solid #555;border-radius:10px;overflow:hidden;margin-top:10px}";
  h += ".bar{height:100%;width:0%;background:#4a7;text-align:center;line-height:24px;color:#fff;transition:width .15s linear}";
  h += "</style></head><body>";

  h += "<h1>QuadRC — квадроцикл з пультом</h1>";
  h += "<div class='card'><b>Прошивка:</b> " + String(FW_NAME) + " " + String(FW_VERSION) + "<br>";
  h += "<b>Дата/час збірки:</b> " + String(FW_BUILD_DATE) + " " + String(FW_BUILD_TIME) + "</div>";

  h += "<div class='card'><h2>Стан</h2><div>Батарея: <b id='batv' class='ok'>--.-- V</b> <span id='batrelay' class='mono'></span></div>";
  h += "<form method='POST' action='/battery_cal' style='margin:8px 0'>";
  h += "<label>Фактична напруга по мультиметру, V <input type='number' step='0.01' min='1' max='60' name='real_v' placeholder='25.20'> <button type='submit'>Калібрувати батарею</button></label>";
  h += "<div class='mono' id='batcal'>raw: --, k: --</div>";
  h += "</form><div id='st' class='mono'>loading...</div></div>";
  h += "<div class='card'><h2>Логи</h2><div><a href='/logs' target='_blank'><button type='button'>Відкрити log.txt</button></a> <a href='/clear_logs' onclick='return confirm(\"Очистити лог?\")'><button type='button' class='danger'>Очистити лог</button></a></div><div class='mono'>Причина останнього reset: <span id='rr'>--</span><br>Датчик швидкості: УВІМКНЕНО. Вхід GPIO35, для open-collector датчика потрібна зовнішня підтяжка.<br>WDT основного циклу: 2000 мс.<br>Heartbeat timer: 2000 мс, RTC snapshot увімкнено. Під час OTA heartbeat тимчасово не перезапускає контролер.</div></div>";
  h += "<div class='card'><h2>Положення керма</h2>";
  h += "<div class='gauge'><div class='zone'></div><div id='steerTarget' class='target'></div><div id='steerPtr' class='ptr'></div></div>";
  h += "<div id='steerTxt' class='mono'>кермо: --</div></div>";

  h += "<form method='POST' action='/save'>";
  h += "<div class='card'><h2>Призначення CRSF-каналів</h2><div class='grid'>";
  addMapBlock(h, "Кермо", "steering", cfg.steering);
  addMapBlock(h, "Газ", "throttle", cfg.throttle);
  addMapBlock(h, "Гальмо", "brake", cfg.brake);
  addMapBlock(h, "Передача F/N/R", "gear", cfg.gear);
  addMapBlock(h, "ARM / дозвіл роботи", "arm", cfg.arm);
  addMapBlock(h, "STOP / аварійна зупинка", "stop", cfg.stop);
  addMapBlock(h, "Замок запалювання", "ignition", cfg.ignition);
  addMapBlock(h, "Стартер", "starter", cfg.starter);
  addMapBlock(h, "Переднє світло", "light", cfg.light);
  h += "</div></div>";

  h += "<div class='card'><h2>Пороги failsafe по каналах CRSF</h2><div class='grid'>";
  for (int i = 0; i < 16; i++) addChannelFailsafeBlock(h, i + 1, cfg.channelFailsafe[i]);
  h += "</div><p>Якщо для будь-якого увімкненого каналу виконується умова порога, спрацьовує failsafe: серви переходять у безпечний стан, реле вимикаються, у статусі показується канал-винуватець.</p></div>";

  h += "<div class='card'><h2>Реле</h2><div class='grid'>";
  h += "<fieldset><legend>Замок запалювання</legend>";
  h += "<label>GPIO " + String(RELAY_IGNITION_PIN) + "</label>";
  h += "<label>Активний рівень "; addRelayLevelSelect(h, "relay_ign_low", cfg.relayIgnitionActiveLow); h += "</label>";
  h += "</fieldset>";
  h += "<fieldset><legend>Стартер</legend>";
  h += "<label>GPIO " + String(RELAY_STARTER_PIN) + "</label>";
  h += "<label>Активний рівень "; addRelayLevelSelect(h, "relay_start_low", cfg.relayStarterActiveLow); h += "</label>";
  h += "</fieldset>";
  h += "<fieldset><legend>Переднє світло</legend>";
  h += "<label>GPIO " + String(RELAY_LIGHT_PIN) + "</label>";
  h += "<label>Активний рівень "; addRelayLevelSelect(h, "relay_light_low", cfg.relayLightActiveLow); h += "</label>";
  h += "</fieldset>";
  h += "</div><p>Стартер працює тільки при увімкненому запалюванні, ARM і відсутності STOP. При втраті CRSF стартер вимикається, але замок запалювання і світло залишаються в останньому стані.</p></div>";

  h += "<div class='card'><h2>Калібрування сервоприводів</h2><div class='mono'>Сервоприводи тут формуються через RMT: безперервний цикл 20 мс із імпульсом 500–2500 мкс. Для 180° серв зазвичай потрібен повний діапазон 500–2500 мкс. Якщо у пам’яті збережені старі 1000–2000 мкс, змініть їх вручну або зробіть скидання налаштувань.</div><div class='grid'>";
  addServoBlock(h, "Серво газу", "sv_throttle", cfg.servoThrottle);
  addServoBlock(h, "Серво гальма", "sv_brake", cfg.servoBrake);
  addServoBlock(h, "Серво передачі", "sv_gear", cfg.servoGear);
  h += "<fieldset><legend>Режим газу</legend>";
  h += "<label>Обробка входу "; addServoModeSelect(h, "throttle_mode", cfg.throttleInputMode); h += "</label>";
  h += "<div class='mono'>повний діапазон: min→center→max; від центру до краю: center→max; односторонній: min→max</div>";
  h += "</fieldset>";
  h += "<fieldset><legend>Режим гальма</legend>";
  h += "<label>Обробка входу "; addServoModeSelect(h, "brake_mode", cfg.brakeInputMode); h += "</label>";
  h += "<div class='mono'>повний діапазон: min→center→max; від центру до краю: center→max; односторонній: min→max</div>";
  h += "</fieldset>";
  h += "<fieldset><legend>Режим сервоприводу передачі</legend>";
  h += "<label>Обробка "; addServoModeSelect(h, "gear_mode", cfg.gearInputMode); h += "</label>";
  h += "<div class='mono'>при поточній логіці F/N/R сервопривід передачі все одно працює як min→center→max; односторонній режим корисний насамперед для газу/гальма</div>";
  h += "</fieldset>";
  h += "<fieldset><legend>Failsafe</legend>";
  h += "<label>газ, мкс "; addNum(h, "fs_throttle", cfg.failsafeThrottleUs, 500, 2500); h += "</label>";
  h += "<label>гальмо, мкс "; addNum(h, "fs_brake", cfg.failsafeBrakeUs, 500, 2500); h += "</label>";
  h += "<label>передача, мкс "; addNum(h, "fs_gear", cfg.failsafeGearUs, 500, 2500); h += "</label>";
  h += "</fieldset>";
  h += "</div></div>";

  h += "<div class='card'><h2>Рульовий актуатор BTS7960</h2><div class='grid'>";
  h += "<fieldset><legend>Датчик Холла керма</legend>";
  h += "<label>left ADC "; addNum(h, "steer_left", cfg.steerHallLeft, 0, 4095); h += "</label>";
  h += "<label>center ADC "; addNum(h, "steer_center", cfg.steerHallCenter, 0, 4095); h += "</label>";
  h += "<label>right ADC "; addNum(h, "steer_right", cfg.steerHallRight, 0, 4095); h += "</label>";
  h += "<label>deadband ADC "; addNum(h, "steer_db", cfg.steerDeadbandAdc, 0, 500); h += "</label>";
  h += "</fieldset>";
  h += "<fieldset><legend>Драйвер</legend>";
  h += "<label>Kp x100 "; addNum(h, "steer_kp", cfg.steerKp_x100, 0, 1000); h += "</label>";
  h += "<label>min duty % "; addNum(h, "steer_min_duty", cfg.steerMinDutyPct, 0, 100); h += "</label>";
  h += "<label>max duty % "; addNum(h, "steer_max_duty", cfg.steerMaxDutyPct, 0, 100); h += "</label>";
  h += "<label>напрямок "; addBoolSelect(h, "steer_act_inv", cfg.steerActuatorInvert); h += "</label>";
  h += "</fieldset>";
  h += "</div></div>";

  h += "<div class='card'><h2>Спідометр</h2>";
  h += "<div class='mono'>Спідометр увімкнено. Вхід датчика: GPIO35. Якщо датчик з відкритим колектором — потрібна зовнішня підтяжка до 3.3V.</div>";
  h += "<label>імпульсів на оберт "; addNum(h, "spd_ppr", cfg.speedPulsesPerRev, 1, 100); h += "</label>";
  h += "<label>довжина окружності колеса, мм "; addNum(h, "spd_circ", cfg.wheelCircumferenceMm, 100, 5000); h += "</label>";
  h += "</div>";

  h += "<div class='card'>";
  h += "<button type='submit'>Зберегти налаштування</button> ";
  h += "<a href='/reset' onclick='return confirm(\"Скинути налаштування?\")'><button type='button' class='danger'>Скинути налаштування</button></a> ";
  h += "<a href='/export_settings'><button type='button'>Вигрузити налаштування</button></a> ";
  h += "<button type='button' onclick=\"document.getElementById('cfgImportFile').click()\">Загрузити налаштування</button>";
  h += "</div></form>";
  h += "<form id='cfgImportForm' method='POST' action='/import_settings' enctype='multipart/form-data' style='display:none'>";
  h += "<input id='cfgImportFile' type='file' name='settings' accept='.txt,.cfg,.ini,text/plain' onchange=\"if(confirm('Загрузити вибраний файл налаштувань у контролер?')) document.getElementById('cfgImportForm').submit();\">";
  h += "</form>";

  h += "<div class='card'><h2>OTA оновлення</h2>";
  h += "<form id='otaForm' method='POST' action='/update' enctype='multipart/form-data'>";
  h += "<label for='fwFile' class='filebtn'>Виберіть файл</label>";
  h += "<span id='fwName' class='filename'>Файл не вибрано</span>";
  h += "<input id='fwFile' type='file' name='firmware' accept='.bin,application/octet-stream'>";
  h += "<br><button id='otaBtn' type='submit'>Завантажити прошивку</button>";
  h += "<div class='progress'><div id='otaBar' class='bar'>0%</div></div>";
  h += "<div id='otaMsg' class='mono'></div>";
  h += "</form></div>";

  h += "<script>";
  h += "async function upd(){try{let r=await fetch('/status');let j=await r.json();";
  h += "let s='CRSF: '+(j.crsf?'OK':'NO')+'\\nARM: '+j.armed+'   STOP: '+j.stop+'   SAFE: '+j.safe+'\\n';";
  h += "s+='WDT: '+j.wdt_timeout_ms+' ms   HB: '+j.heartbeat_timeout_ms+' ms   RTC boots/HB resets: '+j.rtc_boot_counter+'/'+j.rtc_hb_reboots+'\\n';";
  h += "s+='channel FS: '+j.channel_fs+'   trip CH: '+j.channel_fs_trip_ch+'   value: '+j.channel_fs_trip_val+'\\n';";
  h += "s+='steer ADC: '+j.steer_adc+' target: '+j.steer_target+'\\n';";
  h += "s+='реле запалювання: '+j.relay_ignition+'   стартер: '+j.relay_starter+'   світло: '+j.relay_light+'\\n';";
  h += "s+='RMT servo OK T/B/G: '+j.servo_rmt_ok_throttle+'/'+j.servo_rmt_ok_brake+'/'+j.servo_rmt_ok_gear+'\\n';";
  h += "s+='RMT BTS OK R/L: '+j.bts_rmt_ok_rpwm+'/'+j.bts_rmt_ok_lpwm+'\\n';";
  h += "s+='speed: '+j.speed_kmh.toFixed(2)+' km/h, '+j.speed_hz.toFixed(2)+' Hz\\n';";
  h += "s+='packets: '+j.packets+' crcFails: '+j.crcFails+' badFrames: '+j.badFrames+'\\n';s+='servo gas: '+j.servo_throttle_us+' us   servo brake: '+j.servo_brake_us+' us   servo gear: '+j.servo_gear_us+' us\\n';s+='cmd gas: '+j.throttle_cmd01.toFixed(3)+'   cmd brake: '+j.brake_cmd01.toFixed(3)+'   mode gas/brake/gear: '+j.throttle_mode+'/'+j.brake_mode+'/'+j.gear_mode+'\\n\\n';";
  h += "for(let i=0;i<16;i++){s+='CH'+(i+1)+': '+j.ch[i]+' us\\n';}";
  h += "document.getElementById('st').textContent=s;let p=Math.max(0,Math.min(100,j.steer_pct));let t=Math.max(0,Math.min(100,j.steer_target_pct));document.getElementById('steerPtr').style.left=p+'%';document.getElementById('steerTarget').style.left=t+'%';document.getElementById('steerTxt').textContent='фактичне: '+p.toFixed(1)+'%   ціль: '+t.toFixed(1)+'%';}catch(e){document.getElementById('st').textContent=e;}}";
  h += "let fw=document.getElementById('fwFile');let fwName=document.getElementById('fwName');let otaForm=document.getElementById('otaForm');let otaBar=document.getElementById('otaBar');let otaMsg=document.getElementById('otaMsg');let otaBtn=document.getElementById('otaBtn');fw.addEventListener('change',()=>{fwName.textContent=fw.files.length?fw.files[0].name:'Файл не вибрано';});otaForm.addEventListener('submit',(e)=>{e.preventDefault();if(!fw.files.length){otaMsg.textContent='Спочатку виберіть файл прошивки .bin';return;}let fd=new FormData();fd.append('firmware',fw.files[0]);let xhr=new XMLHttpRequest();otaBtn.disabled=true;otaMsg.textContent='Завантаження: '+fw.files[0].name;otaBar.style.width='0%';otaBar.textContent='0%';xhr.upload.onprogress=(ev)=>{if(ev.lengthComputable){let p=Math.round(ev.loaded*100/ev.total);otaBar.style.width=p+'%';otaBar.textContent=p+'%';}};xhr.onload=()=>{otaBar.style.width='100%';otaBar.textContent='100%';otaMsg.textContent=xhr.responseText||'OTA завершено. Перезавантаження...';};xhr.onerror=()=>{otaBtn.disabled=false;otaMsg.textContent='Помилка OTA-завантаження';};xhr.open('POST','/update',true);xhr.send(fd);});setInterval(upd,300);upd();";
  h += "</script>";

  h += "</body></html>";
  return h;
}

int argInt(const String &name, int current, int minv, int maxv) {
  if (!server.hasArg(name)) return current;
  return constrain(server.arg(name).toInt(), minv, maxv);
}

bool argBool(const String &name, bool current) {
  if (!server.hasArg(name)) return current;
  return server.arg(name).toInt() != 0;
}

void readMapArgs(const String &p, ChannelMap &m) {
  m.ch = argInt(p + "_ch", m.ch, 1, 16);
  m.invert = argBool(p + "_inv", m.invert);
  m.minUs = argInt(p + "_min", m.minUs, 800, 2200);
  m.centerUs = argInt(p + "_center", m.centerUs, 800, 2200);
  m.maxUs = argInt(p + "_max", m.maxUs, 800, 2200);
  m.deadbandUs = argInt(p + "_db", m.deadbandUs, 0, 400);
}

void readServoArgs(const String &p, ServoCal &s) {
  s.minUs = argInt(p + "_min", s.minUs, 500, 2500);
  s.centerUs = argInt(p + "_center", s.centerUs, 500, 2500);
  s.maxUs = argInt(p + "_max", s.maxUs, 500, 2500);
}


float adcToSteerPct(uint16_t adc) {
  int left = cfg.steerHallLeft;
  int center = cfg.steerHallCenter;
  int right = cfg.steerHallRight;

  if (adc <= center) {
    float denom = max(1, center - left);
    return constrain(50.0f - ((float)(center - adc) * 50.0f / denom), 0.0f, 50.0f);
  }

  float denom = max(1, right - center);
  return constrain(50.0f + ((float)(adc - center) * 50.0f / denom), 50.0f, 100.0f);
}

String statusJson() {
  String j;
  j.reserve(2600);

  float steer = normalizeSigned(cfg.steering);
  uint16_t target = steeringTargetAdc(steer);
  uint16_t steerAdc = analogRead(STEER_HALL_PIN);

  j += "{";
  j += "\"crsf\":" + String(crsf.connected(300) ? "true" : "false") + ",";
  j += "\"armed\":" + String(armed ? "true" : "false") + ",";
  j += "\"stop\":" + String(stopActive ? "true" : "false") + ",";
  j += "\"safe\":" + String(safeMode ? "true" : "false") + ",";
  j += "\"channel_fs\":" + String(channelFailsafeActive ? "true" : "false") + ",";
  j += "\"channel_fs_trip_ch\":" + String(channelFailsafeTripChannel) + ",";
  j += "\"channel_fs_trip_val\":" + String(channelFailsafeTripValue) + ",";
  j += "\"relay_ignition\":" + String(ignitionRelayOn ? "true" : "false") + ",";
  j += "\"relay_starter\":" + String(starterRelayOn ? "true" : "false") + ",";
  j += "\"relay_light\":" + String(lightRelayOn ? "true" : "false") + ",";
  j += "\"servo_rmt_ok_throttle\":" + String(servoRmtOkThrottle ? "true" : "false") + ",";
  j += "\"servo_rmt_ok_brake\":" + String(servoRmtOkBrake ? "true" : "false") + ",";
  j += "\"servo_rmt_ok_gear\":" + String(servoRmtOkGear ? "true" : "false") + ",";
  j += "\"bts_rmt_ok_rpwm\":" + String(btsRmtOkRpwm ? "true" : "false") + ",";
  j += "\"bts_rmt_ok_lpwm\":" + String(btsRmtOkLpwm ? "true" : "false") + ",";
  j += "\"speed_sensor_enabled\":" + String(SPEED_SENSOR_ENABLED ? "true" : "false") + ",";
  j += "\"reset_reason\":\"" + lastResetReasonText + "\",";
  j += "\"wdt_timeout_ms\":" + String(MAIN_WDT_TIMEOUT_MS) + ",";
  j += "\"heartbeat_timeout_ms\":" + String(HEARTBEAT_TIMEOUT_MS) + ",";
  j += "\"rtc_boot_counter\":" + String(rtcSnap.bootCounter) + ",";
  j += "\"rtc_hb_reboots\":" + String(rtcSnap.heartbeatRebootCounter) + ",";
  j += "\"ota_in_progress\":" + String(otaInProgress ? "true" : "false") + ",";
  j += "\"steer_adc\":" + String(steerAdc) + ",";
  j += "\"steer_target\":" + String(target) + ",";
  j += "\"steer_pct\":" + String(adcToSteerPct(steerAdc), 2) + ",";
  j += "\"steer_target_pct\":" + String(adcToSteerPct(target), 2) + ",";
  j += "\"speed_hz\":" + String(speedHz, 3) + ",";
  j += "\"speed_kmh\":" + String(speedKmh, 3) + ",";
  j += "\"battery_v\":" + String(batteryVoltage, 2) + ",";
  j += "\"battery_raw_v\":" + String(batteryVoltageRaw, 2) + ",";
  j += "\"battery_cal_factor\":" + String(batteryCalFactor, 5) + ",";
  j += "\"battery_adc_v\":" + String(batteryAdcVoltage, 3) + ",";
  j += "\"battery_low\":" + String(batteryLow ? "true" : "false") + ",";
  j += "\"battery_low_threshold\":" + String(BATTERY_LOW_THRESHOLD_V, 2) + ",";
  j += "\"low_battery_relay\":" + String(batteryLow ? "true" : "false") + ",";
  j += "\"packets\":" + String(crsf.goodPackets) + ",";
  j += "\"crcFails\":" + String(crsf.crcFails) + ",";
  j += "\"badFrames\":" + String(crsf.badFrames) + ",";
  j += "\"servo_throttle_us\":" + String(currentServoThrottleUs) + ",";
  j += "\"servo_brake_us\":" + String(currentServoBrakeUs) + ",";
  j += "\"servo_gear_us\":" + String(currentServoGearUs) + ",";
  j += "\"throttle_cmd01\":" + String(currentThrottleCmd01, 3) + ",";
  j += "\"brake_cmd01\":" + String(currentBrakeCmd01, 3) + ",";
  j += "\"throttle_mode\":" + String(cfg.throttleInputMode) + ",";
  j += "\"brake_mode\":" + String(cfg.brakeInputMode) + ",";
  j += "\"gear_mode\":" + String(cfg.gearInputMode) + ",";
  j += "\"ch\":[";
  for (int i = 0; i < 16; i++) {
    if (i) j += ",";
    j += String(crsf.us[i]);
  }
  j += "]}";
  return j;
}


void addKV(String &s, const String &key, const String &value) {
  s += key + "=" + value + "\n";
}

void addMapKV(String &s, const String &p, const ChannelMap &m) {
  addKV(s, p + ".ch", String(m.ch));
  addKV(s, p + ".invert", String(m.invert ? 1 : 0));
  addKV(s, p + ".minUs", String(m.minUs));
  addKV(s, p + ".centerUs", String(m.centerUs));
  addKV(s, p + ".maxUs", String(m.maxUs));
  addKV(s, p + ".deadbandUs", String(m.deadbandUs));
}

void addServoKV(String &s, const String &p, const ServoCal &v) {
  addKV(s, p + ".minUs", String(v.minUs));
  addKV(s, p + ".centerUs", String(v.centerUs));
  addKV(s, p + ".maxUs", String(v.maxUs));
}

String serializeSettingsText() {
  String s;
  s.reserve(9000);

  addKV(s, "file", "QuadRC settings");
  addKV(s, "fw", String(FW_NAME) + " " + String(FW_VERSION));
  addKV(s, "format", "key=value");
  addKV(s, "cfgVersion", String(CFG_VERSION));

  addMapKV(s, "steering", cfg.steering);
  addMapKV(s, "throttle", cfg.throttle);
  addMapKV(s, "brake", cfg.brake);
  addMapKV(s, "gear", cfg.gear);
  addMapKV(s, "arm", cfg.arm);
  addMapKV(s, "stop", cfg.stop);
  addMapKV(s, "ignition", cfg.ignition);
  addMapKV(s, "starter", cfg.starter);
  addMapKV(s, "light", cfg.light);

  addKV(s, "relay.ignitionActiveLow", String(cfg.relayIgnitionActiveLow ? 1 : 0));
  addKV(s, "relay.starterActiveLow", String(cfg.relayStarterActiveLow ? 1 : 0));
  addKV(s, "relay.lightActiveLow", String(cfg.relayLightActiveLow ? 1 : 0));

  addKV(s, "mode.throttle", String(cfg.throttleInputMode));
  addKV(s, "mode.brake", String(cfg.brakeInputMode));
  addKV(s, "mode.gear", String(cfg.gearInputMode));

  addServoKV(s, "servo.throttle", cfg.servoThrottle);
  addServoKV(s, "servo.brake", cfg.servoBrake);
  addServoKV(s, "servo.gear", cfg.servoGear);

  addKV(s, "failsafe.throttleUs", String(cfg.failsafeThrottleUs));
  addKV(s, "failsafe.brakeUs", String(cfg.failsafeBrakeUs));
  addKV(s, "failsafe.gearUs", String(cfg.failsafeGearUs));

  addKV(s, "steer.hallLeft", String(cfg.steerHallLeft));
  addKV(s, "steer.hallCenter", String(cfg.steerHallCenter));
  addKV(s, "steer.hallRight", String(cfg.steerHallRight));
  addKV(s, "steer.deadbandAdc", String(cfg.steerDeadbandAdc));
  addKV(s, "steer.kp_x100", String(cfg.steerKp_x100));
  addKV(s, "steer.minDutyPct", String(cfg.steerMinDutyPct));
  addKV(s, "steer.maxDutyPct", String(cfg.steerMaxDutyPct));
  addKV(s, "steer.actuatorInvert", String(cfg.steerActuatorInvert ? 1 : 0));

  addKV(s, "speed.pulsesPerRev", String(cfg.speedPulsesPerRev));
  addKV(s, "speed.wheelCircumferenceMm", String(cfg.wheelCircumferenceMm));
  addKV(s, "battery.calFactor", String(batteryCalFactor, 5));

  for (int i = 0; i < 16; i++) {
    String p = "chfs." + String(i + 1);
    addKV(s, p + ".enabled", String(cfg.channelFailsafe[i].enabled ? 1 : 0));
    addKV(s, p + ".triggerBelow", String(cfg.channelFailsafe[i].triggerBelow ? 1 : 0));
    addKV(s, p + ".thresholdUs", String(cfg.channelFailsafe[i].thresholdUs));
  }

  return s;
}

bool findKV(const String &txt, const String &key, String &value) {
  String pattern = key + "=";
  int pos = 0;
  while (true) {
    int found = txt.indexOf(pattern, pos);
    if (found < 0) return false;
    if (found == 0 || txt.charAt(found - 1) == '\n' || txt.charAt(found - 1) == '\r') {
      int start = found + pattern.length();
      int end = txt.indexOf('\n', start);
      if (end < 0) end = txt.length();
      value = txt.substring(start, end);
      value.trim();
      return true;
    }
    pos = found + 1;
  }
}

bool getIntKV(const String &txt, const String &key, int &out, int minv, int maxv) {
  String v;
  if (!findKV(txt, key, v)) return false;
  out = constrain(v.toInt(), minv, maxv);
  return true;
}

bool getBoolKV(const String &txt, const String &key, bool &out) {
  int v = 0;
  if (!getIntKV(txt, key, v, 0, 1)) return false;
  out = (v != 0);
  return true;
}

void readMapKV(const String &txt, const String &p, ChannelMap &m) {
  int v;
  bool b;
  if (getIntKV(txt, p + ".ch", v, 1, 16)) m.ch = v;
  if (getBoolKV(txt, p + ".invert", b)) m.invert = b;
  if (getIntKV(txt, p + ".minUs", v, 800, 2200)) m.minUs = v;
  if (getIntKV(txt, p + ".centerUs", v, 800, 2200)) m.centerUs = v;
  if (getIntKV(txt, p + ".maxUs", v, 800, 2200)) m.maxUs = v;
  if (getIntKV(txt, p + ".deadbandUs", v, 0, 400)) m.deadbandUs = v;
}

void readServoKV(const String &txt, const String &p, ServoCal &s) {
  int v;
  if (getIntKV(txt, p + ".minUs", v, 500, 2500)) s.minUs = v;
  if (getIntKV(txt, p + ".centerUs", v, 500, 2500)) s.centerUs = v;
  if (getIntKV(txt, p + ".maxUs", v, 500, 2500)) s.maxUs = v;
}

bool applySettingsText(const String &txt, String &err) {
  if (txt.length() < 20) {
    err = "Файл порожній або занадто малий";
    return false;
  }

  String fileType;
  if (!findKV(txt, "file", fileType) || fileType != "QuadRC settings") {
    err = "Це не файл налаштувань QuadRC";
    return false;
  }

  readMapKV(txt, "steering", cfg.steering);
  readMapKV(txt, "throttle", cfg.throttle);
  readMapKV(txt, "brake", cfg.brake);
  readMapKV(txt, "gear", cfg.gear);
  readMapKV(txt, "arm", cfg.arm);
  readMapKV(txt, "stop", cfg.stop);
  readMapKV(txt, "ignition", cfg.ignition);
  readMapKV(txt, "starter", cfg.starter);
  readMapKV(txt, "light", cfg.light);

  bool b;
  int v;

  if (getBoolKV(txt, "relay.ignitionActiveLow", b)) cfg.relayIgnitionActiveLow = b;
  if (getBoolKV(txt, "relay.starterActiveLow", b)) cfg.relayStarterActiveLow = b;
  if (getBoolKV(txt, "relay.lightActiveLow", b)) cfg.relayLightActiveLow = b;

  if (getIntKV(txt, "mode.throttle", v, 0, 2)) cfg.throttleInputMode = v;
  if (getIntKV(txt, "mode.brake", v, 0, 2)) cfg.brakeInputMode = v;
  if (getIntKV(txt, "mode.gear", v, 0, 2)) cfg.gearInputMode = v;

  readServoKV(txt, "servo.throttle", cfg.servoThrottle);
  readServoKV(txt, "servo.brake", cfg.servoBrake);
  readServoKV(txt, "servo.gear", cfg.servoGear);

  if (getIntKV(txt, "failsafe.throttleUs", v, 500, 2500)) cfg.failsafeThrottleUs = v;
  if (getIntKV(txt, "failsafe.brakeUs", v, 500, 2500)) cfg.failsafeBrakeUs = v;
  if (getIntKV(txt, "failsafe.gearUs", v, 500, 2500)) cfg.failsafeGearUs = v;

  if (getIntKV(txt, "steer.hallLeft", v, 0, 4095)) cfg.steerHallLeft = v;
  if (getIntKV(txt, "steer.hallCenter", v, 0, 4095)) cfg.steerHallCenter = v;
  if (getIntKV(txt, "steer.hallRight", v, 0, 4095)) cfg.steerHallRight = v;
  if (getIntKV(txt, "steer.deadbandAdc", v, 0, 500)) cfg.steerDeadbandAdc = v;
  if (getIntKV(txt, "steer.kp_x100", v, 0, 1000)) cfg.steerKp_x100 = v;
  if (getIntKV(txt, "steer.minDutyPct", v, 0, 100)) cfg.steerMinDutyPct = v;
  if (getIntKV(txt, "steer.maxDutyPct", v, 0, 100)) cfg.steerMaxDutyPct = v;
  if (getBoolKV(txt, "steer.actuatorInvert", b)) cfg.steerActuatorInvert = b;

  if (cfg.steerMinDutyPct > cfg.steerMaxDutyPct) {
    uint8_t t = cfg.steerMinDutyPct;
    cfg.steerMinDutyPct = cfg.steerMaxDutyPct;
    cfg.steerMaxDutyPct = t;
  }

  if (getIntKV(txt, "speed.pulsesPerRev", v, 1, 100)) cfg.speedPulsesPerRev = v;
  if (getIntKV(txt, "speed.wheelCircumferenceMm", v, 100, 5000)) cfg.wheelCircumferenceMm = v;
  String bcf;
  if (findKV(txt, "battery.calFactor", bcf)) {
    float f = bcf.toFloat();
    if (isfinite(f) && f >= 0.50f && f <= 1.50f) {
      batteryCalFactor = f;
      saveBatteryCalibration();
    }
  }

  for (int i = 0; i < 16; i++) {
    String p = "chfs." + String(i + 1);
    if (getBoolKV(txt, p + ".enabled", b)) cfg.channelFailsafe[i].enabled = b;
    if (getBoolKV(txt, p + ".triggerBelow", b)) cfg.channelFailsafe[i].triggerBelow = b;
    if (getIntKV(txt, p + ".thresholdUs", v, 800, 2200)) cfg.channelFailsafe[i].thresholdUs = v;
  }

  saveSettings();
  err = "OK";
  return true;
}

void handleExportSettings() {
  String txt = serializeSettingsText();
  String filename = "quadrc_settings_" + String(FW_VERSION) + ".txt";
  filename.replace(" ", "_");
  filename.replace("/", "_");
  filename.replace(":", "_");

  server.sendHeader("Content-Disposition", "attachment; filename=\"" + filename + "\"");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain; charset=utf-8", txt);
  appendLogLine("Settings exported");
}

void handleImportSettingsUpload() {
  HTTPUpload &upload = server.upload();

  if (upload.status == UPLOAD_FILE_START) {
    otaInProgress = true;
    markMainLoopAlive();
    feedMainWdt();
    importSettingsBuffer = "";
    importSettingsBuffer.reserve(12000);
    logf("Settings import start: %s", upload.filename.c_str());
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    markMainLoopAlive();
    feedMainWdt();
    if (importSettingsBuffer.length() + upload.currentSize < 20000) {
      for (size_t i = 0; i < upload.currentSize; i++) {
        importSettingsBuffer += (char)upload.buf[i];
      }
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    markMainLoopAlive();
    feedMainWdt();
    logf("Settings import upload finished, size=%u", upload.totalSize);
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    appendLogLine("Settings import aborted");
    otaInProgress = false;
  }
}

void handleImportSettingsFinish() {
  markMainLoopAlive();
  feedMainWdt();
  String err;
  bool ok = applySettingsText(importSettingsBuffer, err);
  importSettingsBuffer = "";
  otaInProgress = false;

  if (ok) {
    appendLogLine("Settings imported and saved");
    server.sendHeader("Location", "/", true);
    server.send(302, "text/plain", "settings imported");
  } else {
    logf("Settings import failed: %s", err.c_str());
    server.send(400, "text/plain; charset=utf-8", "Помилка завантаження налаштувань: " + err);
  }
}

String getLogText() {
  String out;
  out.reserve(logBuffer.length() + 128);
  out += "FW: " + String(FW_NAME) + " " + String(FW_VERSION) + "\n";
  out += "Build: " + String(FW_BUILD_DATE) + " " + String(FW_BUILD_TIME) + "\n";
  out += "Last reset: " + lastResetReasonText + "\n";
  out += "Speed sensor enabled: " + String(SPEED_SENSOR_ENABLED ? "YES" : "NO") + "\n";
  out += "Battery ADC pin: GPIO" + String(BATTERY_ADC_PIN) + "\n";
  out += "Low battery relay pin: GPIO" + String(LOW_BATTERY_RELAY_PIN) + "\n";
  out += "Battery low threshold: " + String(BATTERY_LOW_THRESHOLD_V, 2) + " V\n";
  out += "Battery calibration factor: " + String(batteryCalFactor, 5) + "\n";
  out += "WDT timeout ms: " + String(MAIN_WDT_TIMEOUT_MS) + "\n";
  out += "Heartbeat timeout ms: " + String(HEARTBEAT_TIMEOUT_MS) + "\n";
  out += getRtcSnapshotText();
  out += "----- LOG -----\n";
  out += logBuffer;
  return out;
}


void handleBatteryCalSave() {
  updateBatteryMonitor();

  if (!server.hasArg("real_v")) {
    server.send(400, "text/plain; charset=utf-8", "Немає параметра real_v");
    return;
  }

  float realV = server.arg("real_v").toFloat();

  if (realV < 1.0f || realV > 60.0f || batteryVoltageRaw < 1.0f) {
    server.send(400, "text/plain; charset=utf-8", "Неправильне значення напруги або немає вимірювання ADC");
    return;
  }

  batteryCalFactor = realV / batteryVoltageRaw;

  if (!isfinite(batteryCalFactor) || batteryCalFactor < 0.50f || batteryCalFactor > 1.50f) {
    batteryCalFactor = 1.0f;
    server.send(400, "text/plain; charset=utf-8", "Коефіцієнт калібрування вийшов за межі 0.50..1.50");
    return;
  }

  saveBatteryCalibration();
  updateBatteryMonitor();

  logf("Battery calibration saved: real=%.2f raw=%.2f factor=%.5f", realV, batteryVoltageRaw, batteryCalFactor);

  server.sendHeader("Location", "/", true);
  server.send(302, "text/plain", "battery calibration saved");
}

void handleLogs() {
  server.send(200, "text/plain; charset=utf-8", getLogText());
}

void handleClearLogs() {
  logBuffer = "";
  appendLogLine("Лог очищено з web");
  server.sendHeader("Location", "/", true);
  server.send(302, "text/plain", "logs cleared");
}

void handleRoot() {
  server.send(200, "text/html; charset=utf-8", htmlPage());
}

void handleStatus() {
  server.send(200, "application/json; charset=utf-8", statusJson());
}

void handleSave() {
  readMapArgs("steering", cfg.steering);
  readMapArgs("throttle", cfg.throttle);
  readMapArgs("brake", cfg.brake);
  readMapArgs("gear", cfg.gear);
  readMapArgs("arm", cfg.arm);
  readMapArgs("stop", cfg.stop);
  readMapArgs("ignition", cfg.ignition);
  readMapArgs("starter", cfg.starter);
  readMapArgs("light", cfg.light);

  cfg.relayIgnitionActiveLow = argBool("relay_ign_low", cfg.relayIgnitionActiveLow);
  cfg.relayStarterActiveLow = argBool("relay_start_low", cfg.relayStarterActiveLow);
  cfg.relayLightActiveLow = argBool("relay_light_low", cfg.relayLightActiveLow);

  readServoArgs("sv_throttle", cfg.servoThrottle);
  readServoArgs("sv_brake", cfg.servoBrake);
  readServoArgs("sv_gear", cfg.servoGear);
  cfg.throttleInputMode = argInt("throttle_mode", cfg.throttleInputMode, 0, 2);
  cfg.brakeInputMode = argInt("brake_mode", cfg.brakeInputMode, 0, 2);
  cfg.gearInputMode = argInt("gear_mode", cfg.gearInputMode, 0, 2);

  for (int i = 0; i < 16; i++) {
    String idx = String(i + 1);
    cfg.channelFailsafe[i].enabled = argBool("fs_en_" + idx, cfg.channelFailsafe[i].enabled);
    cfg.channelFailsafe[i].triggerBelow = argBool("fs_dir_" + idx, cfg.channelFailsafe[i].triggerBelow);
    cfg.channelFailsafe[i].thresholdUs = argInt("fs_thr_" + idx, cfg.channelFailsafe[i].thresholdUs, 800, 2200);
  }

  cfg.failsafeThrottleUs = argInt("fs_throttle", cfg.failsafeThrottleUs, 500, 2500);
  cfg.failsafeBrakeUs = argInt("fs_brake", cfg.failsafeBrakeUs, 500, 2500);
  cfg.failsafeGearUs = argInt("fs_gear", cfg.failsafeGearUs, 500, 2500);

  cfg.steerHallLeft = argInt("steer_left", cfg.steerHallLeft, 0, 4095);
  cfg.steerHallCenter = argInt("steer_center", cfg.steerHallCenter, 0, 4095);
  cfg.steerHallRight = argInt("steer_right", cfg.steerHallRight, 0, 4095);
  cfg.steerDeadbandAdc = argInt("steer_db", cfg.steerDeadbandAdc, 0, 500);
  cfg.steerKp_x100 = argInt("steer_kp", cfg.steerKp_x100, 0, 1000);
  cfg.steerMinDutyPct = argInt("steer_min_duty", cfg.steerMinDutyPct, 0, 100);
  cfg.steerMaxDutyPct = argInt("steer_max_duty", cfg.steerMaxDutyPct, 0, 100);
  cfg.steerActuatorInvert = argBool("steer_act_inv", cfg.steerActuatorInvert);

  cfg.speedPulsesPerRev = argInt("spd_ppr", cfg.speedPulsesPerRev, 1, 100);
  cfg.wheelCircumferenceMm = argInt("spd_circ", cfg.wheelCircumferenceMm, 100, 5000);

  if (cfg.steerMinDutyPct > cfg.steerMaxDutyPct) {
    uint8_t t = cfg.steerMinDutyPct;
    cfg.steerMinDutyPct = cfg.steerMaxDutyPct;
    cfg.steerMaxDutyPct = t;
  }

  saveSettings();
  appendLogLine("Settings saved from web");
  server.sendHeader("Location", "/", true);
  server.send(302, "text/plain", "saved");
}

void handleReset() {
  setDefaults();
  saveSettings();
  appendLogLine("Settings reset to defaults");
  server.sendHeader("Location", "/", true);
  server.send(302, "text/plain", "reset");
}

void handleUpdateUpload() {
  HTTPUpload &upload = server.upload();

  if (upload.status == UPLOAD_FILE_START) {
    otaInProgress = true;
    markMainLoopAlive();
    feedMainWdt();
    btsStop();
    applyFailsafeOutputs();

    logf("OTA start: %s", upload.filename.c_str());
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
      Serial.println("OTA begin failed");
      appendLogLine("OTA begin failed");
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    markMainLoopAlive();
    feedMainWdt();
    if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
      Serial.println("OTA write failed");
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    markMainLoopAlive();
    feedMainWdt();
    if (Update.end(true)) {
      Serial.printf("OTA OK, size: %u\n", upload.totalSize);
      logf("OTA OK size=%u", upload.totalSize);
    } else {
      Serial.println("OTA end failed");
      appendLogLine("OTA end failed");
      otaInProgress = false;
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    appendLogLine("OTA aborted");
    otaInProgress = false;
  }
}

void handleUpdateFinish() {
  markMainLoopAlive();
  feedMainWdt();
  bool ok = !Update.hasError();
  server.sendHeader("Connection", "close");
  server.send(200, "text/plain; charset=utf-8", ok ? "OTA OK. Перезавантаження..." : "OTA ПОМИЛКА");
  delay(500);
  otaInProgress = false;
  if (ok) ESP.restart();
}

void handleNotFound() {
  server.sendHeader("Location", "http://192.168.4.1/", true);
  server.send(302, "text/plain", "");
}

void setupWeb() {
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
  WiFi.softAP(AP_SSID, AP_PASS);

  dnsServer.start(DNS_PORT, "*", apIP);

  server.on("/", HTTP_GET, handleRoot);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/logs", HTTP_GET, handleLogs);
  server.on("/clear_logs", HTTP_GET, handleClearLogs);
  server.on("/battery_cal", HTTP_POST, handleBatteryCalSave);
  server.on("/export_settings", HTTP_GET, handleExportSettings);
  server.on("/import_settings", HTTP_POST, handleImportSettingsFinish, handleImportSettingsUpload);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/reset", HTTP_GET, handleReset);
  server.on("/update", HTTP_POST, handleUpdateFinish, handleUpdateUpload);
  server.onNotFound(handleNotFound);
  server.begin();
}

// ===================== SETUP / LOOP =====================

void setupPwm() {
  pinMode(BTS_REN_PIN, OUTPUT);
  pinMode(BTS_LEN_PIN, OUTPUT);
  digitalWrite(BTS_REN_PIN, HIGH);
  digitalWrite(BTS_LEN_PIN, HIGH);

  servoRmtOkThrottle = initServoRmtPin(SERVO_THROTTLE_PIN, servoThrottleRmt, currentServoThrottleUs);
  servoRmtOkBrake = initServoRmtPin(SERVO_BRAKE_PIN, servoBrakeRmt, currentServoBrakeUs);
  servoRmtOkGear = initServoRmtPin(SERVO_GEAR_PIN, servoGearRmt, currentServoGearUs);
  btsRmtOkRpwm = initBtsRmtPin(BTS_RPWM_PIN, btsRpwmRmt);
  btsRmtOkLpwm = initBtsRmtPin(BTS_LPWM_PIN, btsLpwmRmt);

  Serial.printf("RMT servo throttle: %s\n", servoRmtOkThrottle ? "OK" : "FAIL");
  Serial.printf("RMT servo brake   : %s\n", servoRmtOkBrake ? "OK" : "FAIL");
  Serial.printf("RMT servo gear    : %s\n", servoRmtOkGear ? "OK" : "FAIL");
  Serial.printf("RMT BTS RPWM      : %s\n", btsRmtOkRpwm ? "OK" : "FAIL");
  Serial.printf("RMT BTS LPWM      : %s\n", btsRmtOkLpwm ? "OK" : "FAIL");
  logf("RMT init servo T/B/G=%d/%d/%d BTS R/L=%d/%d", servoRmtOkThrottle, servoRmtOkBrake, servoRmtOkGear, btsRmtOkRpwm, btsRmtOkLpwm);

  applyFailsafeOutputs();
}

void setupPins() {
  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(STATUS_LED_PIN, LOW);

  pinMode(RELAY_IGNITION_PIN, OUTPUT);
  pinMode(RELAY_STARTER_PIN, OUTPUT);
  pinMode(RELAY_LIGHT_PIN, OUTPUT);
  pinMode(LOW_BATTERY_RELAY_PIN, OUTPUT);
  setLowBatteryRelay(false);
  allRelaysOff();

  pinMode(STEER_HALL_PIN, INPUT);
  pinMode(BATTERY_ADC_PIN, INPUT);
#if defined(ADC_11db)
  analogSetPinAttenuation(BATTERY_ADC_PIN, ADC_11db);
#endif
#if SPEED_SENSOR_ENABLED
  pinMode(SPEED_HALL_PIN, INPUT); // GPIO35 не має внутрішньої підтяжки
  attachInterrupt(digitalPinToInterrupt(SPEED_HALL_PIN), speedISR, RISING);
#endif
}

void setup() {
  Serial.begin(115200);
  delay(300);
  bootMs = millis();
  logBuffer.reserve(LOG_BUFFER_SIZE + 256);
  initRtcSnapshotOnBoot();
  lastResetReasonText = resetReasonToString(esp_reset_reason());
  appendLogLine("BOOT reason=" + lastResetReasonText);
  appendLogLine(getRtcSnapshotText());

  Serial.println();
  Serial.println("================================");
  Serial.print(FW_NAME); Serial.print(" "); Serial.println(FW_VERSION);
  Serial.print("Build: "); Serial.print(FW_BUILD_DATE); Serial.print(" "); Serial.println(FW_BUILD_TIME);
  Serial.printf("ESP32 Arduino core: %d.%d.%d\n",
                ESP_ARDUINO_VERSION_MAJOR,
                ESP_ARDUINO_VERSION_MINOR,
                ESP_ARDUINO_VERSION_PATCH);
  Serial.printf("CRSF RX/TX: GPIO%d / GPIO%d\n", CRSF_RX_PIN, CRSF_TX_PIN);

  setupMainWdt();
  setupHeartbeatTimer();
  loadSettings();
  loadBatteryCalibration();
  appendLogLine("Settings loaded");
  logf("Battery calibration factor=%.5f", batteryCalFactor);
  setupPins();
  appendLogLine("Pins configured");
  setupPwm();
  appendLogLine("PWM/RMT initialized");
  crsf.begin();
  appendLogLine("CRSF UART started");
  setupWeb();
  appendLogLine("Web AP started on 192.168.4.1");

  lastSpeedCalcMs = millis();

  Serial.println("AP: QuadRC");
  Serial.println("Open: http://192.168.4.1/");
  Serial.println("================================");
  logf("Boot complete. Reset=%s, SpeedSensor=%s, BatteryADC=GPIO%d, LowBatRelay=GPIO%d, BatCal=%.5f", lastResetReasonText.c_str(), SPEED_SENSOR_ENABLED ? "EN" : "DIS", BATTERY_ADC_PIN, LOW_BATTERY_RELAY_PIN, batteryCalFactor);
}

void loop() {
  markMainLoopAlive();
  feedMainWdt();
  dnsServer.processNextRequest();
  server.handleClient();
  feedMainWdt();

  crsf.update();
  updateSpeedometer();
  updateBatteryMonitor();
  controlLoop();
  updateRtcSnapshot();
  feedMainWdt();

  static uint32_t lastLedMs = 0;
  static bool led = false;
  uint32_t now = millis();

  if (now - lastLedMs >= STATUS_LED_BLINK_MS) {
    lastLedMs = now;
    led = !led;
    digitalWrite(STATUS_LED_PIN, led);
  }
}
