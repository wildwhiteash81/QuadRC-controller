/*
  ==================================================================================================
  QuadRC Controller / «квадроцикл з пультом»
  ==================================================================================================

  Файл-основа: quadrc_controller_v1_16_6_11_76_advanced_settings_url_fix.ino
  Документована версія вихідного коду: v1.16.6.11.78 ukrainian documented header
  Платформа: ESP32 / Arduino core

  Призначення:
    Центральний контролер наземного чотириколісного ровера/квадроцикла з апаратним
    CRSF/ELRS-радіоканалом, WEB-пультом, телеметрією, відео/HUD, GPS-картою,
    сторінкою типу Mission Planner та WEB-OTA оновленням.

  --------------------------------------------------------------------------------------------------
  1. Загальна ідея проєкту
  --------------------------------------------------------------------------------------------------

  Цей скетч об'єднує в одному ESP32 декілька підсистем:

    1) Приймання та декодування CRSF / ELRS від апаратного RC-приймача.
    2) Формування команд керма, газу, гальма, передачі F/N/R та релейних виходів.
    3) Керування рульовим актуатором через BTS7960 із зворотним зв'язком по датчику положення.
    4) Керування трьома сервовиходами: газ, гальмо, передача.
    5) Альтернативне керування через WEB-інтерфейс і через Remote TX12.
    6) Основний пульт оператора у браузері.
    7) Сторінку розширених налаштувань /advanced_settings.
    8) Відеосторінку /video та вбудований go2rtc/WebRTC iframe.
    9) Сторінку /mp з Mission Planner-подібною картою та маршрутами.
   10) Сторінку /map з GPS-картою.
   11) MPU6050 для pitch/roll HUD.
   12) DroneCAN/CAN-компас для heading HUD.
   13) GPS u-blox UBX NAV-PVT.
   14) Фізичний спідометр на датчику Холла та одометр.
   15) Контроль батареї та low-battery relay.
   16) OTA через WEB.
   17) Експорт/імпорт налаштувань.
   18) Журналювання важливих подій у RAM-буфер.
   19) Внутрішній WDT/heartbeat-механізм контролю зависання основного loop().

  Важливо:
    Це не «чистий» автопілот і не просто WEB-пульт. Тут одночасно працюють RC,
    WEB, GPS, карта, телеметрія, відеооверлеї та сервісні налаштування. Тому будь-які
    зміни потрібно робити малими кроками й після кожної правки перевіряти, що не
    зламалися інші сторінки та режими керування.

  --------------------------------------------------------------------------------------------------
  2. Актуальні WEB-сторінки та маршрути
  --------------------------------------------------------------------------------------------------

  Основні сторінки:

    /                    основний WEB-пульт оператора.
                         Відео, HUD, батарея, зв'язок, компас, pitch/roll, джойстик,
                         кнопки WEB/Remote TX12/CRSF/ARM/запалювання/світло/стартер,
                         індикатор керма, одометр і мінікарта.

    /advanced_settings   правильний URL розширених налаштувань.
                         Налаштування каналів CRSF, failsafe, серво, рульового актуатора,
                         батареї, MPU6050, компаса, GPS/місій, автовозврату,
                         експорт/імпорт, OTA, логи та монітор CRSF-каналів.

    /advansed_settings   старий помилковий URL залишений тільки для сумісності.
                         Він виконує 301 redirect на /advanced_settings.
                         НЕ видаляти без потреби: в оператора могли залишитися старі закладки.

    /video               окрема fullscreen/HUD-відеосторінка.

    /map                 окрема GPS-карта.

    /mp                  Mission Planner-подібна сторінка: карта, waypoint-місії,
                         керування місією та відеофрейм go2rtc.

  Основні JSON/API маршрути:

    /status              головний JSON статусу. Його читають основна сторінка,
                         /advanced_settings, /video, /mp та частина відлагоджувальних блоків.
                         Не змінювати структуру без перевірки всіх сторінок.

    /gps.json            компактний GPS JSON для карт.

    /return_path.json    точки breadcrumb/auto-return.

    /auto_return_status
    /auto_return_set
    /auto_return_config  керування та налаштування аварійного повернення.

    /webcontrol          команди WEB-пульта.

    /remote_tx12         увімкнення/вимкнення режиму Remote TX12.

    /mission/*           збереження, завантаження, видалення, старт/пауза/стоп місії.

    /battery_cal
    /mpu_cal
    /compass_*           калібрування батареї, MPU6050 та DroneCAN-компаса.

    /export_settings
    /import_settings
    /save
    /reset
    /update              сервісні операції, збереження налаштувань, OTA.

  --------------------------------------------------------------------------------------------------
  3. Мережеві параметри
  --------------------------------------------------------------------------------------------------

  Основний режим: Wi-Fi STA у мережі MikroTik.

    static IP: 192.168.4.21
    gateway:   192.168.4.1
    mask:      255.255.255.0
    DNS:       192.168.4.1

  Fallback AP:

    IP fallback AP: 192.168.4.22

  go2rtc/WebRTC:

    GO2RTC_HOST   192.168.4.30
    GO2RTC_PORT   1984
    GO2RTC_STREAM cam

  Розміри відеофреймів:

    Основна сторінка: 1024 x 608
    /mp:              640 x 380

  --------------------------------------------------------------------------------------------------
  4. Основний pinout ESP32
  --------------------------------------------------------------------------------------------------

  CRSF / ELRS:

    CRSF RX  GPIO16
    CRSF TX  GPIO17
    UART2, 420000 baud, SERIAL_8N1

  DroneCAN / TWAI compass:

    CAN TX   GPIO5
    CAN RX   GPIO4

  MPU6050 I2C:

    SDA      GPIO14
    SCL      GPIO15

  GPS u-blox UBX NAV-PVT:

    GPS RX   GPIO12     ESP32 приймає TX GPS
    GPS TX   -1         ESP32 нічого не передає у GPS

  Серво/RMT outputs:

    Газ      GPIO25
    Гальмо   GPIO26
    Передача GPIO27

  Рульовий актуатор через BTS7960:

    RPWM     GPIO32
    LPWM     GPIO33
    REN      GPIO18
    LEN      GPIO19

  Датчики:

    STEER_HALL_PIN  GPIO34   положення керма, ADC, тільки вхід
    SPEED_HALL_PIN  GPIO35   фізичний датчик швидкості, тільки вхід
    BATTERY_ADC_PIN  GPIO36   вимірювання батареї 1, ADC, тільки вхід
    BATTERY2_ADC_PIN GPIO39   вимірювання батареї 2, ADC1/VN, тільки вхід

  Реле:

    LOW_BATTERY_RELAY_PIN  -1     реле батареї 1 вимкнене програмно
    LOW_BATTERY2_RELAY_PIN GPIO13 реле низької напруги батареї 2
    RELAY_IGNITION_PIN     GPIO21
    RELAY_STARTER_PIN     GPIO22
    RELAY_LIGHT_PIN       GPIO23
    COMPANION_RELAY_PIN   GPIO3

  Індикація:

    STATUS_LED_PIN GPIO2

  Важливі апаратні примітки:

    - GPIO34/GPIO35/GPIO36 є входами. Не намагатися використовувати їх як виходи.
    - GPIO35 не має внутрішньої підтяжки. Для датчика швидкості з відкритим колектором
      потрібна зовнішня підтяжка.
    - GPIO3 є UART0 RX. Використання GPIO3 під companion relay може заважати
      прошивці/Serial при неправильній зовнішній обв'язці. Не міняти без перевірки заліза.
    - GPIO12 на ESP32 є strapping pin. У попередніх відладках цей пін вже створював
      проблеми при прошивці/boot, якщо зовнішній модуль тримав неправильний рівень.

  --------------------------------------------------------------------------------------------------
  5. CRSF / ELRS і логіка каналів
  --------------------------------------------------------------------------------------------------

  Клас CrsfReceiver декодує:

    - CRSF_FRAMETYPE_RC_CHANNELS_PACKED
    - CRSF_FRAMETYPE_LINK_STATISTICS

  Сирі CRSF-канали перетворюються у мікросекунди за типовою схемою:

    CRSF/ELRS raw 172..1811 -> приблизно 988..2012 us.

  Налаштування призначення каналів зберігаються в NVS і задають, який CRSF-канал відповідає за:

    - steering_ch   кермо
    - throttle_ch   газ
    - brake_ch      гальмо
    - gear_ch       передача F/N/R
    - arm_ch        ARM
    - stop_ch       CRSF/STOP
    - ignition_ch   запалювання
    - starter_ch    стартер
    - light_ch      світло

  ВАЖЛИВО:

    loadSettings() НЕ повинен викликати applyUnifiedControlMapping() після читання NVS.
    Інакше користувацькі призначення CRSF-каналів будуть перетиратися дефолтною картою
    після OTA/перезавантаження.

  У /advanced_settings доданий монітор CRSF-каналів:

    - показує сирі CH1..CH16 у мікросекундах;
    - показує поточні призначення під каналами;
    - показує перераховані значення: кермо/газ/гальмо/передача/ARM/запалювання/світло/стартер.

  Цей монітор потрібен саме для діагностики випадків, коли основна сторінка показує
  вже перераховану команду, а потрібно побачити, що реально віддає пульт.

  --------------------------------------------------------------------------------------------------
  6. Джерела керування та пріоритети
  --------------------------------------------------------------------------------------------------

  У системі можуть брати участь декілька джерел:

    CRSF       апаратний ELRS/CRSF-приймач;
    WEB        локальний WEB-пульт із джойстиком/WASD;
    TX12       Remote TX12 через браузер/ПК;
    MISSION    автономна місія по waypoint;
    RETURN     аварійне повернення по breadcrumbs.

  controlLoop() вибирає активне джерело та застосовує failsafe-логіку.

  Важливі особливості:

    - WEB STOP залишений як окремий внутрішній обробник.
    - На UI кнопка STOP перейменовувалася в CRSF, але id='webStop' і стара логіка
      обробника можуть залишатися для сумісності.
    - При втраті CRSF ходова частина переходить у failsafe, стартер вимикається.
    - Замок запалювання та світло спеціально не завжди вимикаються при втраті CRSF:
      це зроблено свідомо, щоб не погасити живлення/світло у невдалий момент.

  --------------------------------------------------------------------------------------------------
  7. Рульовий актуатор, серво та ходова логіка
  --------------------------------------------------------------------------------------------------

  Кермо:

    - BTS7960 керує напрямком/потужністю актуатора;
    - положення керма читається через STEER_HALL_PIN GPIO34;
    - є калібрування min/center/max;
    - на основній сторінці є графічний індикатор «Положення керма».

  Серво:

    - throttle servo GPIO25;
    - brake servo GPIO26;
    - gear servo GPIO27;
    - PWM формується через RMT-хелпери, без ESP32Servo.

  Налаштування калібрувань серво та керма зберігаються в NVS.

  --------------------------------------------------------------------------------------------------
  8. Фізичний спідометр та одометр
  --------------------------------------------------------------------------------------------------

  SPEED_HALL_PIN GPIO35 використовується як фізичний датчик швидкості.

  Швидкість і пробіг рахуються НЕ по GPS, а по датчику швидкості:

    speedPulsesPerRev      кількість імпульсів на оберт;
    wheelCircumferenceMm   довжина кола колеса у мм.

  Одометр:

    odometerTotalKm     загальний пробіг;
    odometerSessionKm   пробіг за поточну сесію від увімкнення живлення.

  В інтерфейсі одометр показується в метрах із розділенням пробілом кожні 3 знаки:

    12 345 м

  Швидкість датчика показується у км/год.

  NVS-збереження загального одометра:

    ODOMETER_SAVE_DELTA_KM      0.50 км, тобто приблизно кожні 500 м;
    ODOMETER_SAVE_INTERVAL_MS   300000 мс, тобто раз на 5 хвилин.

  Збереження виконується тільки якщо були нові імпульси та виконана умова по відстані
  або по часу. Це зменшує знос flash порівняно із записом раз на 60 секунд.

  --------------------------------------------------------------------------------------------------
  9. Батарея та low-battery relay
  --------------------------------------------------------------------------------------------------

  BATTERY_ADC_PIN GPIO36 читає напругу батареї 1 через дільник.
  BATTERY2_ADC_PIN GPIO39 читає напругу батареї 2 через окремий дільник.

  У коді є:

    - коефіцієнт калібрування battery_cal_factor для батареї 1;
    - пороги low/release для батареї 1;
    - LOW_BATTERY_RELAY_PIN = -1, тобто реле батареї 1 вимкнене;
    - пороги low/release для батареї 2;
    - LOW_BATTERY2_RELAY_PIN GPIO13 — реле низької напруги батареї 2.

  /advanced_settings містить калібрування батареї 1 та показ raw/ADC/calculated values для обох батарей.

  --------------------------------------------------------------------------------------------------
  10. MPU6050 attitude / Pitch-Roll HUD
  --------------------------------------------------------------------------------------------------

  MPU6050 підключений по I2C на GPIO14/GPIO15.

  Він використовується для:

    - pitch_deg;
    - roll_deg;
    - HUD-оверлеїв на основній сторінці, /video та /mp;
    - відладки у /advanced_settings.

  У цій гілці Pitch інвертований:

    mpuPitchDeg = -(mpuRawPitchDeg - mpuPitchOffsetDeg)

  Нульове калібрування pitch/roll зберігається в NVS і залишається робочим: після калібрування
  pitch має бути близько 0, просто напрямок зміни pitch інвертований.

  --------------------------------------------------------------------------------------------------
  11. DroneCAN / CAN compass
  --------------------------------------------------------------------------------------------------

  Компас працює через TWAI/CAN.

  У коді є мінімальна DroneCAN-логіка:

    - dynamic node ID allocator;
    - NodeStatus;
    - читання MAG2;
    - розрахунок heading;
    - калібрування min/max/offset/scale/heading offset;
    - вибір орієнтації встановлення компаса у /advanced_settings.

  За замовчуванням використовується старий режим: стрілка на корпусі компаса дивиться вперед,
  курс рахується з X/Y. У версії 11.79 додано вибір осей forward/right, тому компас можна
  встановити стрілкою вниз, якщо вказати відповідний режим "стрілка вниз" і після цього
  повторити калібрування компаса.

  Heading виводиться в HUD і на сторінках стану.

  --------------------------------------------------------------------------------------------------
  12. GPS, карта та місії
  --------------------------------------------------------------------------------------------------

  GPS:

    - u-blox UBX NAV-PVT;
    - UART RX на GPIO12;
    - мінімальний UBX parser без важкої GPS-бібліотеки.

  /map:

    - окрема GPS-карта;
    - маркер ровера;
    - трек;
    - шари Leaflet/Esri.

  Основна сторінка:

    - має мінікарту справа у блоці керування;
    - нижній край мінікарти підганяється до нижнього краю відеофрейма;
    - правий край вирівнюється відносно кнопкового блока CRSF/1.

  /mp:

    - Mission Planner-подібна сторінка;
    - точки маршруту;
    - імпорт/експорт/збереження місій через SPIFFS;
    - live-статус місії;
    - відеофрейм go2rtc.

  --------------------------------------------------------------------------------------------------
  13. Auto Return / breadcrumbs
  --------------------------------------------------------------------------------------------------

  У коді є аварійне повернення по власному сліду при повній втраті CRSF і WEB.

  Основні елементи:

    - накопичення breadcrumbs;
    - return path JSON;
    - стани WAIT/turn/follow;
    - налаштування pulse/speed/turn thresholds;
    - сторінка/ендпоінти auto_return_*.

  На основній сторінці статус return показується компактно у верхньому рядку поруч із GPS.

  --------------------------------------------------------------------------------------------------
  14. WEB-інтерфейс і важливі UI-примітки
  --------------------------------------------------------------------------------------------------

  Основна сторінка має залишатися максимально легкою та робочою:

    - не повертати туди приховані великі блоки advanced settings;
    - не ламати id елементів, які використовує JavaScript;
    - не перейменовувати id='webStop' без перевірки, навіть якщо візуально кнопка називається CRSF;
    - не змінювати структуру /status без перевірки /, /video, /mp, /advanced_settings.

  Важливі візуальні елементи:

    - відеофрейм go2rtc/WebRTC;
    - battery overlay;
    - link overlay RSSI/LQ/SNR/GPS;
    - compass tape;
    - pitch tape;
    - roll arc;
    - crosshair;
    - джойстик і WASD;
    - графічний індикатор керма;
    - одометр;
    - мінікарта.

  --------------------------------------------------------------------------------------------------
  15. Settings / NVS
  --------------------------------------------------------------------------------------------------

  Preferences / NVS використовується для:

    - основних налаштувань control/mixer/channel mapping;
    - калібрувань керма та серво;
    - battery calibration;
    - MPU calibration;
    - compass calibration;
    - auto-return settings;
    - загальний одометр odoKm.

  Важливе правило:

    setDefaults() і applyUnifiedControlMapping() можна використовувати для первинної схеми,
    але не можна примусово застосовувати unified mapping після завантаження збережених налаштувань.

  --------------------------------------------------------------------------------------------------
  16. OTA / імпорт-експорт / SPIFFS
  --------------------------------------------------------------------------------------------------

  OTA:

    - /update приймає прошивку через WEB;
    - після успішного OTA ESP32 перезавантажується.

  Експорт/імпорт:

    - /export_settings;
    - /import_settings.

  SPIFFS:

    - використовується для зберігання місій/маршрутів.

  --------------------------------------------------------------------------------------------------
  17. WDT, heartbeat і RTC snapshot
  --------------------------------------------------------------------------------------------------

  У коді є внутрішній захист від зависань:

    - esp_task_wdt;
    - heartbeat timer;
    - RTC snapshot стану;
    - логування причин/станів при перезапуску.

  Це окремий внутрішній захист самого ESP32-контролера і не те саме, що зовнішній
  WDT-модуль з опторозв'язкою з іншого проєкту.

  --------------------------------------------------------------------------------------------------
  18. Що особливо НЕ ламати під час наступних правок
  --------------------------------------------------------------------------------------------------

    1) Не видаляти сумісність /advansed_settings -> /advanced_settings без явного рішення.
    2) Не повертати виклик applyUnifiedControlMapping() у loadSettings().
    3) Не міняти id HTML-елементів без пошуку їх у JavaScript.
    4) Не змінювати /status без перевірки всіх сторінок, які його читають.
    5) Не робити частий запис одометра в NVS; поточний компроміс 500 м / 5 хвилин.
    6) Не чіпати GPIO12 без розуміння boot/strapping-ризиків.
    7) Не міняти GPIO3 companion relay без перевірки Serial/boot і зовнішньої обв'язки.
    8) Не змішувати GPS-швидкість і фізичний спідометр: одометр має рахуватися по датчику.
    9) Не прибирати старі внутрішні імена на кшталт webStop тільки через візуальне перейменування.
   10) Після будь-яких змін WEB-сторінок перевіряти JavaScript-синтаксис, інакше може померти
       вся динаміка /advanced_settings або основної сторінки.

  --------------------------------------------------------------------------------------------------
  19. Практика розробки цієї гілки
  --------------------------------------------------------------------------------------------------

  Для подальших змін краще робити маленькі версії:

    v1.16.6.11.79_...
    v1.16.6.11.80_...

  Після кожної версії перевіряти:

    - чи відкривається /;
    - чи відкривається /advanced_settings;
    - чи працює редирект /advansed_settings;
    - чи живе динаміка /status;
    - чи немає падіння JS у консолі браузера;
    - чи видно CRSF CH1..CH16;
    - чи не скинулися призначення CRSF-каналів після перезавантаження;
    - чи не зламалися /video, /map і /mp;
    - чи OTA вибирає файл і прошивається.

  ==================================================================================================
*/

#include <Arduino.h>
#if __has_include(<esp32-hal-rmt.h>)
  #include <esp32-hal-rmt.h>
#endif
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <Update.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <driver/twai.h>
#include <driver/i2c.h>
#include <FS.h>
#include <SPIFFS.h>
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

#define CAN_TX_PIN GPIO_NUM_5
#define CAN_RX_PIN GPIO_NUM_4
#define CAN_COMPASS_BITRATE TWAI_TIMING_CONFIG_1MBITS()

#define MPU6050_SDA_PIN 14
#define MPU6050_SCL_PIN 15
#define MPU6050_ADDR 0x68
#define MPU6050_I2C_PORT I2C_NUM_0

#define GPS_RX_PIN 12
#define GPS_TX_PIN -1
#define GPS_BAUD 115200
#define MISSION_FILE_PATH "/mission.json"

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
#define LOW_BATTERY_RELAY_PIN -1
#define LOW_BATTERY_RELAY_ACTIVE_LOW true

// Дільник основної 6S Li-Ion/LiPo батареї: повна батарея 25.2 В.
// Рекомендована схема підключення:
// +BAT1 ---[199k]---+---[1k optional]--- GPIO36
//                   |
//               [24.5k]
//                   |
//                  GND
// GPIO36 ---[100 нФ..1 мкФ]--- GND, конденсатор біля ESP32.
static const float BATTERY_R1_OHM = 199000.0f;
static const float BATTERY_R2_OHM = 24500.0f;
static const float BATTERY_DIVIDER_K = (BATTERY_R1_OHM + BATTERY_R2_OHM) / BATTERY_R2_OHM;
static const float BATTERY_ADC_REF_V = 3.30f;
static const float BATTERY_LOW_THRESHOLD_V = 22.80f;
static const float BATTERY_LOW_RELEASE_V = 23.00f;
static const float BATTERY_FILTER_ALPHA = 0.10f;
static const float BATTERY_PERCENT_MIN_V = 20.40f;
static const float BATTERY_PERCENT_MAX_V = 25.20f;

#define BATTERY2_ADC_PIN 39
#define LOW_BATTERY2_RELAY_PIN 13
#define LOW_BATTERY2_RELAY_ACTIVE_LOW true

// Дільник для другої 6S Li-Ion/LiPo батареї: повна батарея 25.2 В.
// Рекомендована схема підключення:
//
// +BAT2 ---[199k]---+---[1k optional]--- GPIO39
//                   |
//               [24.5k]
//                   |
//                  GND
//
// GPIO39 ---[100 нФ..1 мкФ]--- GND, конденсатор біля ESP32.
//
// Увага:
// GPIO39 — тільки вхід ADC1, внутрішньої підтяжки не має.
// Мінус другої батареї повинен бути з'єднаний із GND ESP32.
static const float BATTERY2_R1_OHM = 199000.0f;
static const float BATTERY2_R2_OHM = 24500.0f;
static const float BATTERY2_DIVIDER_K = (BATTERY2_R1_OHM + BATTERY2_R2_OHM) / BATTERY2_R2_OHM;
static const float BATTERY2_ADC_REF_V = 3.30f;
static const float BATTERY2_LOW_THRESHOLD_V = 20.00f;
static const float BATTERY2_LOW_RELEASE_V = 20.20f;
static const float BATTERY2_FILTER_ALPHA = 0.10f;
static const float BATTERY2_PERCENT_MIN_V = 20.00f;
static const float BATTERY2_PERCENT_MAX_V = 25.20f;

// ADS1015 fuel level input on the same I2C bus as MPU6050.
// Wiring:
//   ADS1015 VDD  -> 3.3V
//   ADS1015 GND  -> GND
//   ADS1015 SDA  -> GPIO14
//   ADS1015 SCL  -> GPIO15
//   ADS1015 ADDR -> GND, address 0x48
//   3.3V ---[330 Ohm]---+--- ADS1015 A0
//                        |
//                   fuel sender
//                        |
//                       GND
// Sender: 110 Ohm empty, 7 Ohm full.
// If ADS1015 is missing / disconnected from I2C, firmware reports 0% fuel.
// Sender diagnostics are separated: ADS1015 I2C fault, sender open circuit, sender short to GND.
#define ADS1015_ADDR 0x48
static const float FUEL_PULLUP_OHM = 330.0f;
static const float FUEL_PULLUP_V = 3.30f;
static const float FUEL_EMPTY_OHM = 110.0f;
static const float FUEL_FULL_OHM = 7.0f;
static const float FUEL_SENSOR_SHORT_OHM = 2.0f;   // below this: short to GND / wiring fault
static const float FUEL_SENSOR_OPEN_OHM = 135.0f;  // above this: open sender / broken wire
static const int16_t FUEL_ADS_OPEN_RAW_MIN = 2035; // ADS1015 saturates if A0 is pulled up to 3.3V
static const float FUEL_FILTER_ALPHA = 0.08f;
static const uint32_t FUEL_UPDATE_MS = 1000UL;
static const uint32_t ADS1015_I2C_TIMEOUT_MS = 25UL;
static const float ADS1015_PGA_1V024_LSB_V = 0.0005f; // ADS1015, +/-1.024 V, 12-bit effective

static const uint32_t WEB_CONTROL_TIMEOUT_MS = 500;
static const uint32_t CAN_COMPASS_TIMEOUT_MS = 3000;

// Релейні виходи. Якщо GPIO21/22/23 зайняті — змінити тут.
#define RELAY_IGNITION_PIN 21   // замок запалювання
#define RELAY_STARTER_PIN  22   // стартер
#define RELAY_LIGHT_PIN    23   // переднє світло

#define STATUS_LED_PIN 2
#define STATUS_LED_BLINK_MS 250  // перемикання кожні 250 мс = 2 миготіння на секунду

// Companion computer P_ON relay.
// GPIO3 -> IN релейного модуля.
// Реле активне LOW: HIGH = OFF, LOW = натискання P_ON на GND.
#define COMPANION_RELAY_PIN 3
#define COMPANION_START_DELAY_MS 30000UL
#define COMPANION_PULSE_MS 1000UL
#define COMPANION_REBOOT_HOLD_MS 5000UL
#define COMPANION_REBOOT_RELEASE_MS 3000UL
#define COMPANION_REBOOT_FINAL_PULSE_MS 1000UL

// Companion computer / go2rtc WebRTC video+audio.
// ESP32 не обробляє відео/аудіо, тільки відкриває iframe браузера.
#define GO2RTC_HOST "192.168.4.30"
#define GO2RTC_PORT 1984
#define GO2RTC_STREAM "cam"

// Розмір відеофрейму в основному WEB-пульті, не роздільна здатність камери.
// Міняти тут, якщо треба інший розмір саме на головній сторінці "/".
#define WEB_VIDEO_FRAME_W 1024
#define WEB_VIDEO_FRAME_H 608

// Розмір відеофрейму на сторінці Mission Planner "/mp".
// Залишено таким, як було.
#define MP_VIDEO_FRAME_W 640
#define MP_VIDEO_FRAME_H 380

// Масштаб HUD тільки для окремої fullscreen-сторінки /video.
// Основний WEB-пульт і /mp це не зачіпає.
#define VIDEO_FULLSCREEN_HUD_SCALE 1.3f

// Crosshair на fullscreen-сторінці /video.
// OFFSET_X/OFFSET_Y дозволяють змістити приціл від геометричного центру кадру.
#define VIDEO_CROSSHAIR_SIZE 100
#define VIDEO_CROSSHAIR_GAP 30
#define VIDEO_CROSSHAIR_THICK 3
#define VIDEO_CROSSHAIR_DOT 3
#define VIDEO_CROSSHAIR_OFFSET_X 0
#define VIDEO_CROSSHAIR_OFFSET_Y 0
#define VIDEO_CROSSHAIR_COLOR "#99ff99"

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

static const char *STA_SSID = "qc";
static const char *STA_PASS = "02ff29b79c";

static const char *AP_SSID = "QuadRC";
static const char *AP_PASS = "";       // резервна AP відкрита; клієнт налаштовується статично

static const char *FW_NAME = "QuadRC Controller";
static const char *FW_VERSION = "v2.98 fuel bar less rounded";
static const char *FW_BUILD_DATE = __DATE__;
static const char *FW_BUILD_TIME = __TIME__;

static const uint32_t STA_CONNECT_TIMEOUT_MS = 60000UL;
static const uint32_t MAIN_WDT_TIMEOUT_MS = 2000;
static const uint32_t HEARTBEAT_TIMEOUT_MS = 2000;
static const uint32_t HEARTBEAT_TIMER_PERIOD_US = 250000; // 250 ms

IPAddress staIP(192, 168, 4, 21);
IPAddress staGateway(192, 168, 4, 1);
IPAddress networkMask(255, 255, 255, 0);
IPAddress staDns(192, 168, 4, 1);

IPAddress fallbackApIP(192, 168, 4, 22);

bool wifiStaConnected = false;
bool wifiFallbackApActive = false;

WebServer server(80);
Preferences prefs;
String importSettingsBuffer;

// ===================== GPS UBX =====================

struct GpsState {
  bool fix = false;
  bool valid = false;
  uint8_t fixType = 0;
  uint8_t numSV = 0;
  double lat = 0.0;
  double lon = 0.0;
  double altM = 0.0;
  double gSpeedMS = 0.0;
  double headingDeg = 0.0;
  uint32_t iTOW = 0;
  uint32_t lastPvtMs = 0;
  uint32_t goodPvt = 0;
  uint32_t badFrames = 0;
  uint32_t bytes = 0;
};

GpsState gps;

// ===================== MISSION EXECUTOR =====================

static const uint8_t MISSION_MAX_WP = 50;
static const float MISSION_WP_RADIUS_M = 4.0f;
static const uint32_t MISSION_GPS_TIMEOUT_MS = 3000;

// ===================== AUTO RETURN / BREADCRUMBS =====================
// Аварійне повернення по власному сліду при повній втраті CRSF і WEB.
static const uint32_t AUTO_RETURN_WAIT_MS = 300000UL;
static const uint32_t AUTO_RETURN_GPS_TIMEOUT_MS = 5000UL;
static const uint16_t AUTO_RETURN_MAX_POINTS = 5000;
static const float AUTO_RETURN_BREADCRUMB_STEP_M = 2.5f;
static const float AUTO_RETURN_MIN_RECORD_SPEED_MPS = 0.35f;
static const uint8_t AUTO_RETURN_MIN_POINTS = 5;
static const float AUTO_RETURN_WP_RADIUS_M = 4.0f;
static const float AUTO_RETURN_TURN_OK_DEG = 25.0f;
static const float AUTO_RETURN_TURN_ABORT_M = 3.0f;
static const uint32_t AUTO_RETURN_TURN_MAX_MS = 25000UL;
static const uint32_t AUTO_RETURN_TURN_PULSE_MS = 1000UL;
static const float AUTO_RETURN_TURN_THROTTLE = 0.14f;
static const float AUTO_RETURN_FOLLOW_THROTTLE = 0.16f;
static const float AUTO_RETURN_TARGET_SPEED_KMH = 3.0f;
static const float AUTO_RETURN_STEER_FULL_ERROR_DEG_DEFAULT = 45.0f;
static const float AUTO_RETURN_LINE_GAIN_DEG_PER_M_DEFAULT = 4.0f;
static const bool AUTO_RETURN_REAL_DRIVE = true;

// Runtime AUTO RETURN settings. Defaults are above; actual values are loaded from NVS.
// These settings are intentionally separate from Mission Planner settings.
uint32_t autoReturnWaitMs = AUTO_RETURN_WAIT_MS;
uint32_t autoReturnGpsTimeoutMs = AUTO_RETURN_GPS_TIMEOUT_MS;
float autoReturnBreadcrumbStepM = AUTO_RETURN_BREADCRUMB_STEP_M;
float autoReturnMinRecordSpeedMps = AUTO_RETURN_MIN_RECORD_SPEED_MPS;
uint8_t autoReturnMinPoints = AUTO_RETURN_MIN_POINTS;
float autoReturnWpRadiusM = AUTO_RETURN_WP_RADIUS_M;
float autoReturnTurnOkDeg = AUTO_RETURN_TURN_OK_DEG;
float autoReturnTurnAbortM = AUTO_RETURN_TURN_ABORT_M;
uint32_t autoReturnTurnMaxMs = AUTO_RETURN_TURN_MAX_MS;
uint32_t autoReturnTurnPulseMs = AUTO_RETURN_TURN_PULSE_MS;
float autoReturnTurnThrottle = AUTO_RETURN_TURN_THROTTLE;
float autoReturnFollowThrottle = AUTO_RETURN_FOLLOW_THROTTLE;
float autoReturnTargetSpeedKmh = AUTO_RETURN_TARGET_SPEED_KMH;
float autoReturnPulsePeriodS = 3.0f;
float autoReturnPulseDutyPct = 35.0f;
float autoReturnSteerFullErrorDeg = AUTO_RETURN_STEER_FULL_ERROR_DEG_DEFAULT;
float autoReturnLineGainDegPerM = AUTO_RETURN_LINE_GAIN_DEG_PER_M_DEFAULT;
bool autoReturnRealDrive = AUTO_RETURN_REAL_DRIVE;

float missionThrottlePct = 18.0f;
float missionTargetSpeedKmh = 5.0f;
float missionPulsePeriodS = 3.0f;
float missionPulseDutyPct = 35.0f;
float missionTurnOnlyErrorDeg = 45.0f;
float missionSteerFullErrorDeg = 45.0f;
float missionLineGainDegPerM = 4.0f;

struct MissionWp {
  double lat;
  double lon;
  float speed;
  float holdS;
};

MissionWp missionWp[MISSION_MAX_WP];
uint8_t missionWpCount = 0;
uint8_t missionCurrentWp = 0;
bool missionLoaded = false;
bool missionRunning = false;
bool missionPaused = false;
bool missionCompleted = false;
bool missionFailsafe = false;
String missionStatusText = "idle";
String missionPauseReason = "";
bool missionUserPaused = false;
bool missionAutoPaused = false;
double missionLegStartLat = 0.0;
double missionLegStartLon = 0.0;
float missionCrossTrackM = 0.0f;
bool missionPulseOn = false;
float missionCurrentSpeedKmh = 0.0f;
float missionDistanceToWpM = 0.0f;
float missionBearingToWpDeg = 0.0f;
float missionHeadingErrorDeg = 0.0f;
float missionCmdSteer = 0.0f;
float missionCmdThrottle = 0.0f;
float missionCmdBrake = 0.0f;
int8_t missionCmdGear = 1;
uint32_t missionStartedMs = 0;
uint32_t missionLastUpdateMs = 0;

enum AutoReturnState : uint8_t {
  AUTO_RETURN_IDLE = 0,
  AUTO_RETURN_WAIT_LINK = 1,
  AUTO_RETURN_TURN = 2,
  AUTO_RETURN_FOLLOW = 3,
  AUTO_RETURN_DONE = 4,
  AUTO_RETURN_ABORT = 5
};

struct AutoReturnPoint {
  int32_t latE7;
  int32_t lonE7;
};

// Компактне зберігання breadcrumb-точок:
// int32 lat/lon * 1e7 = 8 байт на точку замість double+double+ms.
static inline AutoReturnPoint autoReturnMakePoint(double lat, double lon) {
  AutoReturnPoint p;
  p.latE7 = (int32_t)lround(lat * 10000000.0);
  p.lonE7 = (int32_t)lround(lon * 10000000.0);
  return p;
}

static inline double autoReturnLat(const AutoReturnPoint &p) {
  return (double)p.latE7 * 1e-7;
}

static inline double autoReturnLon(const AutoReturnPoint &p) {
  return (double)p.lonE7 * 1e-7;
}

AutoReturnPoint autoReturnPath[AUTO_RETURN_MAX_POINTS];
uint16_t autoReturnHead = 0;
uint16_t autoReturnCount = 0;
uint32_t autoReturnLostSinceMs = 0;
uint32_t autoReturnStateSinceMs = 0;
AutoReturnState autoReturnState = AUTO_RETURN_IDLE;
String autoReturnStatusText = "idle";
bool autoReturnEnabled = false;
String autoReturnAbortReason = "";
int16_t autoReturnTargetLogical = -1;
double autoReturnLegStartLat = 0.0;
double autoReturnLegStartLon = 0.0;
double autoReturnTurnStartLat = 0.0;
double autoReturnTurnStartLon = 0.0;
float autoReturnDistanceToTargetM = 0.0f;
float autoReturnBearingToTargetDeg = 0.0f;
float autoReturnHeadingErrorDeg = 0.0f;
float autoReturnCrossTrackM = 0.0f;
float autoReturnCmdThrottle = 0.0f;
float autoReturnCmdBrake = 0.0f;
float autoReturnCmdSteer = 0.0f;
int8_t autoReturnCmdGear = 1;
bool autoReturnPulseOn = false;
uint32_t autoReturnStartedMs = 0;
uint32_t autoReturnLastRecordMs = 0;
double autoReturnLastRecordLat = 0.0;
double autoReturnLastRecordLon = 0.0;

static const uint16_t GPS_UBX_MAX_PAYLOAD = 128;
uint8_t gpsUbxState = 0;
uint8_t gpsUbxCls = 0;
uint8_t gpsUbxId = 0;
uint16_t gpsUbxLen = 0;
uint16_t gpsUbxPos = 0;
uint8_t gpsUbxCkA = 0;
uint8_t gpsUbxCkB = 0;
uint8_t gpsUbxPayload[GPS_UBX_MAX_PAYLOAD];

uint16_t rdU16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

int32_t rdI32(const uint8_t *p) {
  return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}

uint32_t rdU32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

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
HardwareSerial GPSSerial(1);

static const uint8_t CRSF_FRAMETYPE_RC_CHANNELS_PACKED = 0x16;
static const uint8_t CRSF_FRAMETYPE_LINK_STATISTICS = 0x14;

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

  uint32_t lastLinkStatsMs = 0;
  uint8_t uplinkRssi1 = 0;
  uint8_t uplinkRssi2 = 0;
  uint8_t uplinkLq = 0;
  int8_t uplinkSnr = 0;

  void begin() {
    for (int i = 0; i < 16; i++) {
      us[i] = 1500;
      raw[i] = 992;
    }
    lastLinkStatsMs = 0;
    uplinkRssi1 = 0;
    uplinkRssi2 = 0;
    uplinkLq = 0;
    uplinkSnr = 0;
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
      return;
    }

    if (type == CRSF_FRAMETYPE_LINK_STATISTICS && len >= 6) {
      parseLinkStatistics(&frame[3], len - 2);
      return;
    }
  }

  void parseLinkStatistics(const uint8_t *p, uint8_t payloadLen) {
    if (payloadLen < 4) return;

    // CRSF Link Statistics:
    // p[0] uplink RSSI antenna 1, p[1] uplink RSSI antenna 2,
    // p[2] uplink LQ, p[3] uplink SNR.
    // RSSI у CRSF зазвичай передається як позитивна величина dBm, на екрані показуємо зі знаком мінус.
    uplinkRssi1 = p[0];
    uplinkRssi2 = p[1];
    uplinkLq = p[2];
    uplinkSnr = (int8_t)p[3];
    lastLinkStatsMs = millis();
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
void applyUnifiedControlMapping();
void normalizeThrottleBrakeFromCenter(const ChannelMap &m, float &throttle, float &brake);
float signedThrottleFromUs(int v);
void splitSignedThrottleBrake(float signedStick, float &throttle, float &brake, float *signedOut = nullptr);
void splitCrsfCh3ThrottleBrake(float &throttle, float &brake, float *signedOut = nullptr);
void ignitionLightFromSelector(const ChannelMap &m, bool &ignitionOn, bool &lightOn);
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
void setupAds1015Fuel();
void updateFuelMonitor();
bool ads1015WriteReg16(uint8_t reg, uint16_t value);
bool ads1015ReadReg16(uint8_t reg, uint16_t &value);
bool ads1015ReadA0(float &voltage, int16_t &raw12);
void fuelSetDisconnected();
float calcFuelPercentFromResistance(float ohm);
void setLowBatteryRelay(bool on);
void loadBatteryCalibration();
void saveBatteryCalibration();
void loadOdometer();
void saveOdometer(bool force);
void handleBatteryCalSave();
void handleWebControl();
void handleRemoteTx12();
extern bool companionRebootActive;
extern uint8_t companionRebootStage;
bool startCompanionReboot();
void handleCompanionReboot();
const char *companionRebootStageName();
uint32_t companionRebootStageLeftMs(uint32_t now);
bool webControlAlive();
String webControlSourceName();
void resetWebControlState();
void setupCanCompass();
void updateCanCompass();
void setupMpu6050();
void updateMpu6050();
void loadMpuCalibration();
void saveMpuCalibration();
void handleMpuCalibrate();
void loadCompassCalibration();
void saveCompassCalibration();
void resetCompassCalibration();
void handleCompassCalStart();
void handleCompassCalSave();
void handleCompassCalReset();
void handleCompassHeadingSet();
void handleCompassOrientationSet();
const char *compassOrientationName(uint8_t orient);
void setupGps();
void updateGps();
void handleGpsJson();
void handleMapPage();
String videoOverlayPage();
void handleVideoOverlayPage();
void handleMissionPlannerPage();
void handleMissionSave();
void handleMissionLoad();
void handleMissionDelete();
void handleMissionRunStart();
void handleMissionRunPause();
void handleMissionRunStop();
void handleMissionConfig();
bool setupMissionStorage();
bool loadMissionFromStorage();
bool parseMissionJson(const String &txt);
void updateMissionNavigation();
float missionDistanceM(double lat1, double lon1, double lat2, double lon2);
float missionBearingDeg(double lat1, double lon1, double lat2, double lon2);
float missionAngleErrorDeg(float target, float current);
float missionCrossTrackErrorM(double lat1, double lon1, double lat2, double lon2, double lat, double lon);
void missionApplyPause(bool pause, const String &reason);
void autoReturnUpdate(bool crsfOk, bool webOk);
void autoReturnRecordBreadcrumb(bool controlPresent);
bool autoReturnDriving();
bool autoReturnGpsReady();
bool autoReturnReady();
void autoReturnAbort(const String &reason);
void autoReturnStopDone(const String &reason);
String autoReturnStateName();
String autoReturnPathJson();
void handleReturnPathJson();
void normalizeAutoReturnSettings();
void loadAutoReturnSettings();
void saveAutoReturnSettings();
String jsonNum(double v, uint8_t decimals);
String jsonEscape(const String &in);
String autoReturnConfigJson();
void handleAutoReturnConfig();
void handleAutoReturnStatus();
void handleReturnPathJson();
void missionStop(const char *reason);
bool gpsProcessByte(uint8_t b);
void gpsHandleUbxFrame(uint8_t cls, uint8_t id, const uint8_t *payload, uint16_t len);
void updateCompassCalibrationSamples(float x, float y, float z);
float calcCalibratedHeading(float x, float y, float z);
bool mpuWriteReg(uint8_t reg, uint8_t val);
bool mpuReadRegs(uint8_t reg, uint8_t *buf, uint8_t len);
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

  // Unified functional mapping for both CRSF and Remote TX12:
  // CH3 throttle/brake from center stick, CH4 steer, CH6 ignition/light selector,
  // CH8 gear, CH10 starter, CH12 ARM. CH9/CH11 reserved. STOP is not a channel.
  cfg.steering = makeMap(4, false, 988, 1500, 2012, 20);
  cfg.throttle = makeMap(3, false, 988, 1500, 2012, 20);
  cfg.brake    = makeMap(3, false, 988, 1500, 2012, 20);
  cfg.gear     = makeMap(8, false, 988, 1500, 2012, 120);
  cfg.arm      = makeMap(12, false, 988, 1500, 2012, 120);
  cfg.stop     = makeMap(16, false, 988, 1500, 2012, 120); // unused by channel logic
  cfg.ignition = makeMap(6, false, 988, 1500, 2012, 120);
  cfg.starter  = makeMap(10, false, 988, 1500, 2012, 120);
  cfg.light    = makeMap(6, false, 988, 1500, 2012, 120);

  // Більшість готових релейних модулів — active LOW.
  cfg.relayIgnitionActiveLow = true;
  cfg.relayStarterActiveLow = true;
  cfg.relayLightActiveLow = true;

  cfg.throttleInputMode = SERVO_INPUT_MODE_FULL_RANGE;
  cfg.brakeInputMode = SERVO_INPUT_MODE_ONE_SIDED_MIN_TO_MAX;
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

void applyUnifiedControlMapping() {
  // Preserve servo calibration, relay polarity, failsafe thresholds etc., but force the
  // current project channel concept so old NVS channel assignments cannot conflict.
  cfg.steering = makeMap(4, false, 988, 1500, 2012, 20);
  cfg.throttle = makeMap(3, false, 988, 1500, 2012, 20);
  cfg.brake    = makeMap(3, false, 988, 1500, 2012, 20);
  cfg.gear     = makeMap(8, false, 988, 1500, 2012, 120);
  cfg.arm      = makeMap(12, false, 988, 1500, 2012, 120);
  cfg.stop     = makeMap(16, false, 988, 1500, 2012, 120); // STOP is not a channel anymore
  cfg.ignition = makeMap(6, false, 988, 1500, 2012, 120); // LOW off, MID ignition, HIGH ignition+light
  cfg.starter  = makeMap(10, false, 988, 1500, 2012, 120);
  cfg.light    = makeMap(6, false, 988, 1500, 2012, 120);
}

uint32_t autoReturnClampU32(uint32_t v, uint32_t lo, uint32_t hi) {
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

void normalizeAutoReturnSettings() {
  autoReturnWaitMs = autoReturnClampU32(autoReturnWaitMs, 10000UL, 900000UL);          // 10 s .. 15 min
  autoReturnGpsTimeoutMs = autoReturnClampU32(autoReturnGpsTimeoutMs, 1000UL, 15000UL);
  autoReturnBreadcrumbStepM = constrain(autoReturnBreadcrumbStepM, 0.5f, 20.0f);
  autoReturnMinRecordSpeedMps = constrain(autoReturnMinRecordSpeedMps, 0.0f, 5.0f);
  if (autoReturnMinPoints < 2) autoReturnMinPoints = 2;
  if (autoReturnMinPoints > 50) autoReturnMinPoints = 50;
  autoReturnWpRadiusM = constrain(autoReturnWpRadiusM, 1.0f, 20.0f);
  autoReturnTurnOkDeg = constrain(autoReturnTurnOkDeg, 5.0f, 90.0f);
  autoReturnTurnAbortM = constrain(autoReturnTurnAbortM, 1.0f, 20.0f);
  autoReturnTurnMaxMs = autoReturnClampU32(autoReturnTurnMaxMs, 5000UL, 60000UL);
  autoReturnTurnPulseMs = autoReturnClampU32(autoReturnTurnPulseMs, 200UL, 5000UL);
  autoReturnTurnThrottle = constrain(autoReturnTurnThrottle, 0.0f, 0.60f);
  autoReturnFollowThrottle = constrain(autoReturnFollowThrottle, 0.0f, 0.60f);
  autoReturnTargetSpeedKmh = constrain(autoReturnTargetSpeedKmh, 0.5f, 20.0f);
  autoReturnPulsePeriodS = constrain(autoReturnPulsePeriodS, 1.0f, 10.0f);
  autoReturnPulseDutyPct = constrain(autoReturnPulseDutyPct, 0.0f, 100.0f);
  autoReturnSteerFullErrorDeg = constrain(autoReturnSteerFullErrorDeg, 10.0f, 120.0f);
  autoReturnLineGainDegPerM = constrain(autoReturnLineGainDegPerM, 0.0f, 20.0f);
}

void loadAutoReturnSettings() {
  prefs.begin("quadrc", true);
  autoReturnWaitMs = prefs.getUInt("arWaitMs", AUTO_RETURN_WAIT_MS);
  autoReturnGpsTimeoutMs = prefs.getUInt("arGpsMs", AUTO_RETURN_GPS_TIMEOUT_MS);
  autoReturnBreadcrumbStepM = prefs.getFloat("arStepM", AUTO_RETURN_BREADCRUMB_STEP_M);
  autoReturnMinRecordSpeedMps = prefs.getFloat("arMinSpd", AUTO_RETURN_MIN_RECORD_SPEED_MPS);
  autoReturnMinPoints = prefs.getUChar("arMinPts", AUTO_RETURN_MIN_POINTS);
  autoReturnWpRadiusM = prefs.getFloat("arWpRad", AUTO_RETURN_WP_RADIUS_M);
  autoReturnTurnOkDeg = prefs.getFloat("arTurnOk", AUTO_RETURN_TURN_OK_DEG);
  autoReturnTurnAbortM = prefs.getFloat("arTurnAbort", AUTO_RETURN_TURN_ABORT_M);
  autoReturnTurnMaxMs = prefs.getUInt("arTurnMax", AUTO_RETURN_TURN_MAX_MS);
  autoReturnTurnPulseMs = prefs.getUInt("arTurnPulse", AUTO_RETURN_TURN_PULSE_MS);
  autoReturnTurnThrottle = prefs.getFloat("arTurnThr", AUTO_RETURN_TURN_THROTTLE);
  autoReturnFollowThrottle = prefs.getFloat("arFollowThr", AUTO_RETURN_FOLLOW_THROTTLE);
  autoReturnTargetSpeedKmh = prefs.getFloat("arTargetSpd", AUTO_RETURN_TARGET_SPEED_KMH);
  autoReturnPulsePeriodS = prefs.getFloat("arPulsePer", 3.0f);
  autoReturnPulseDutyPct = prefs.getFloat("arPulseDuty", 35.0f);
  autoReturnSteerFullErrorDeg = prefs.getFloat("arSteerFull", AUTO_RETURN_STEER_FULL_ERROR_DEG_DEFAULT);
  autoReturnLineGainDegPerM = prefs.getFloat("arLineGain", AUTO_RETURN_LINE_GAIN_DEG_PER_M_DEFAULT);
  autoReturnRealDrive = prefs.getBool("arRealDrv", AUTO_RETURN_REAL_DRIVE);
  prefs.end();
  normalizeAutoReturnSettings();
}

void saveAutoReturnSettings() {
  normalizeAutoReturnSettings();
  prefs.begin("quadrc", false);
  prefs.putUInt("arWaitMs", autoReturnWaitMs);
  prefs.putUInt("arGpsMs", autoReturnGpsTimeoutMs);
  prefs.putFloat("arStepM", autoReturnBreadcrumbStepM);
  prefs.putFloat("arMinSpd", autoReturnMinRecordSpeedMps);
  prefs.putUChar("arMinPts", autoReturnMinPoints);
  prefs.putFloat("arWpRad", autoReturnWpRadiusM);
  prefs.putFloat("arTurnOk", autoReturnTurnOkDeg);
  prefs.putFloat("arTurnAbort", autoReturnTurnAbortM);
  prefs.putUInt("arTurnMax", autoReturnTurnMaxMs);
  prefs.putUInt("arTurnPulse", autoReturnTurnPulseMs);
  prefs.putFloat("arTurnThr", autoReturnTurnThrottle);
  prefs.putFloat("arFollowThr", autoReturnFollowThrottle);
  prefs.putFloat("arTargetSpd", autoReturnTargetSpeedKmh);
  prefs.putFloat("arPulsePer", autoReturnPulsePeriodS);
  prefs.putFloat("arPulseDuty", autoReturnPulseDutyPct);
  prefs.putFloat("arSteerFull", autoReturnSteerFullErrorDeg);
  prefs.putFloat("arLineGain", autoReturnLineGainDegPerM);
  prefs.putBool("arRealDrv", autoReturnRealDrive);
  prefs.end();
}


void loadSettings() {
  setDefaults();

  prefs.begin("quadrc", true);
  // AUTO RETURN is intentionally OFF after every boot. The enable flag is not restored from NVS.
  autoReturnEnabled = false;
  size_t len = prefs.getBytesLength("cfg");
  if (len == sizeof(Settings)) {
    Settings temp;
    prefs.getBytes("cfg", &temp, sizeof(Settings));
    if (temp.magic == CFG_MAGIC && temp.version == CFG_VERSION) {
      cfg = temp;
    }
  }
  prefs.end();

  // Do NOT force CRSF channel mapping after loading saved settings.
  // Defaults are applied only by setDefaults() for empty NVS / first boot.

  // v11.91: brake is no longer a two-position / separate-channel function.
  // It is always proportional force from the lower half of the throttle stick:
  // CH3 below center -> brake 0.0..1.0 -> brake servo minUs..maxUs.
  cfg.brakeInputMode = SERVO_INPUT_MODE_ONE_SIDED_MIN_TO_MAX;

  loadAutoReturnSettings();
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

void normalizeThrottleBrakeFromCenter(const ChannelMap &m, float &throttle, float &brake) {
  float s = normalizeSigned(m);
  if (s > 0.0f) {
    throttle = constrain(s, 0.0f, 1.0f);
    brake = 0.0f;
  } else if (s < 0.0f) {
    throttle = 0.0f;
    brake = constrain(-s, 0.0f, 1.0f);
  } else {
    throttle = 0.0f;
    brake = 0.0f;
  }
}

// v11.94 shared throttle/brake splitter.
// Signed stick convention: +1.0 = full throttle, -1.0 = full brake.
float signedThrottleFromUs(int v) {
  int mn = cfg.throttle.minUs;
  int ce = cfg.throttle.centerUs;
  int mx = cfg.throttle.maxUs;
  int db = cfg.throttle.deadbandUs;

  // Guard against corrupted / old calibration values.
  if (!(mn < ce && ce < mx && (ce - mn) > 50 && (mx - ce) > 50)) {
    mn = 988;
    ce = 1500;
    mx = 2012;
    db = 20;
  }

  float signedStick = 0.0f;
  if (v > ce + db) {
    signedStick = (float)(v - ce - db) / (float)max(1, mx - ce - db);
  } else if (v < ce - db) {
    signedStick = -(float)(ce - db - v) / (float)max(1, ce - mn - db);
  }

  signedStick = constrain(signedStick, -1.0f, 1.0f);
  if (cfg.throttle.invert) signedStick = -signedStick;
  return signedStick;
}

void splitSignedThrottleBrake(float signedStick, float &throttle, float &brake, float *signedOut) {
  signedStick = constrain(signedStick, -1.0f, 1.0f);
  if (signedOut) *signedOut = signedStick;

  if (signedStick > 0.0f) {
    throttle = signedStick;
    brake = 0.0f;
  } else if (signedStick < 0.0f) {
    throttle = 0.0f;
    brake = -signedStick;
  } else {
    throttle = 0.0f;
    brake = 0.0f;
  }
}

// CRSF throttle/brake is deliberately taken from physical CH3 raw CRSF,
// not from the saved "brake" channel and not from a switch mapping.
// This prevents old saved mappings from turning brake into 0/1.
void splitCrsfCh3ThrottleBrake(float &throttle, float &brake, float *signedOut) {
  splitSignedThrottleBrake(signedThrottleFromUs(crsf.us[2]), throttle, brake, signedOut);
}

void ignitionLightFromSelector(const ChannelMap &m, bool &ignitionOn, bool &lightOn) {
  int8_t pos = readThreePosition(m);
  // LOW -> ignition OFF + light OFF; MID -> ignition ON; HIGH -> ignition ON + light ON.
  ignitionOn = (pos >= 0);
  lightOn = (pos > 0);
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

// Live telemetry for steering setup/debug.
// Positive value means RPWM is active after steerActuatorInvert is applied.
// Negative value means LPWM is active after steerActuatorInvert is applied.
int16_t steerDriveSignedDuty = 0;

void btsStop() {
  steerDriveSignedDuty = 0;
  if (btsRmtOkRpwm) writeBtsDutyRmt(BTS_RPWM_PIN, btsRpwmRmt, 0);
  if (btsRmtOkLpwm) writeBtsDutyRmt(BTS_LPWM_PIN, btsLpwmRmt, 0);
}

void btsDrive(int16_t signedDuty) {
  signedDuty = constrain(signedDuty, -(int16_t)BTS_DUTY_MAX, (int16_t)BTS_DUTY_MAX);

  if (cfg.steerActuatorInvert) signedDuty = -signedDuty;

  // Actual BTS7960 output direction, after inversion:
  // >0 = RPWM, <0 = LPWM, 0 = STOP.
  steerDriveSignedDuty = signedDuty;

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

// Одометр считается от физического датчика скорости, не от GPS.
// total сохраняется в NVS, session сбрасывается при каждом включении питания.
double odometerTotalKm = 0.0;
double odometerSessionKm = 0.0;
double odometerLastSavedKm = 0.0;
uint32_t odometerLastSaveMs = 0;
bool odometerDirty = false;
static const double ODOMETER_SAVE_DELTA_KM = 0.50;   // писать NVS примерно каждые 500 м
static const uint32_t ODOMETER_SAVE_INTERVAL_MS = 300000UL; // или раз в 5 минут

uint32_t lastBatteryCalcMs = 0;
float batteryAdcVoltage = 0.0f;
float batteryVoltageRaw = 0.0f;
float batteryVoltage = 0.0f;
float batteryPercent = 0.0f;
bool batteryLow = false;
bool lowBatteryRelayState = false;
float batteryCalFactor = 1.0f;

float battery2AdcVoltage = 0.0f;
float battery2VoltageRaw = 0.0f;
float battery2Voltage = 0.0f;
float battery2Percent = 0.0f;
bool battery2Low = false;
bool lowBattery2RelayState = false;

// Fuel level via ADS1015 A0.
bool fuelAds1015Ok = false;
bool fuelSensorOpen = false;
bool fuelSensorShort = false;
bool fuelFilterReady = false;
uint32_t fuelLastReadMs = 0;
uint32_t fuelLastGoodMs = 0;
uint32_t fuelGoodReads = 0;
uint32_t fuelBadReads = 0;
float fuelAdcVoltage = 0.0f;
float fuelSenderOhm = 0.0f;
float fuelPercentRaw = 0.0f;
float fuelPercent = 0.0f;
int16_t fuelAdsRaw = 0;

// WEB-керування: альтернативне джерело команд замість CRSF.
bool webControlEnabled = false;
uint32_t webControlLastMs = 0;
float webSteer = 0.0f;       // -1.0 ... +1.0
float webThrottle = 0.0f;    // 0.0 ... 1.0
float webBrake = 0.0f;       // 0.0 ... 1.0
int8_t webGear = 0;          // -1 / 0 / +1
bool webArm = false;
bool webStop = false;
bool webIgnition = false;
bool webStarter = false;
bool webLight = false;

// CAN / DroneCAN компас CUAV C-Compass.
bool canCompassOk = false;
bool canCompassSeen = false;
bool canCompassStarted = false;
uint32_t canCompassLastMs = 0;
uint8_t canCompassNodeId = 0;
uint8_t canCompassSensorId = 0;
float canMagX = 0.0f;
float canMagY = 0.0f;
float canMagZ = 0.0f;
float canCompassHeadingDeg = 0.0f;
uint32_t canRxFrames = 0;
uint32_t canTxFrames = 0;
uint32_t canAllocReqFrames = 0;
uint32_t canAllocRespFrames = 0;
uint32_t canLastRxMs = 0;
uint32_t canLastTxMs = 0;
uint32_t canLastNodeStatusMs = 0;
uint32_t canMagFrames = 0;
uint32_t canLastId = 0;
uint16_t canLastTypeId = 0;
uint8_t canLastSrcNodeId = 0;
uint8_t canLastDlc = 0;
uint8_t canNodeStatusTransferId = 0;
uint8_t canAllocTransferId = 0;
int canInstallErr = 0;
int canStartErr = 0;
uint32_t canUpdateCalls = 0;
uint32_t canBusState = 255;
uint32_t canMsgsToRx = 0;
uint32_t canMsgsToTx = 0;
uint32_t canTxFailed = 0;
uint32_t canRxMissed = 0;
uint32_t canBusError = 0;
uint32_t canArbLost = 0;
uint8_t canAllocReqB0 = 0;
uint8_t canAllocReqB1 = 0;
uint8_t canAllocRespB0 = 0;
uint8_t canAllocRespB1 = 0;
uint8_t canAllocUid[16] = {};
uint8_t canAllocUidLen = 0;
uint8_t canAllocLastPayloadLen = 0;
uint32_t canAllocMultiRespFrames = 0;

// Стан коректного триетапного DroneCAN dynamic node allocation:
// 6 байт UID + 6 байт UID + 4 байти UID.
static const uint32_t CAN_ALLOC_FOLLOWUP_TIMEOUT_MS = 500UL;
uint32_t canAllocLastAcceptedMs = 0;
uint32_t canAllocStageMismatch = 0;
uint32_t canAllocTimeoutResets = 0;
uint8_t canAllocLastAcceptedStage = 0;
uint8_t canAllocRequestedNodeId = 0;

// Калібрування компаса.
bool compassCalActive = false;
bool compassCalHasSamples = false;
float compassMinX = 0.0f;
float compassMaxX = 0.0f;
float compassMinY = 0.0f;
float compassMaxY = 0.0f;
float compassMinZ = 0.0f;
float compassMaxZ = 0.0f;
float compassOffsetX = 0.0f;
float compassOffsetY = 0.0f;
float compassOffsetZ = 0.0f;
float compassScaleX = 1.0f;
float compassScaleY = 1.0f;
float compassScaleZ = 1.0f;
float compassHeadingOffsetDeg = 0.0f;
uint32_t compassCalSamples = 0;

// Орієнтація встановлення компаса.
// Курс рахується як heading = atan2(-rightAxis, forwardAxis).
// Це дозволяє ставити компас не тільки стрілкою вперед, а й стрілкою вниз/вгору,
// якщо правильно вибрати, яка вісь датчика фактично дивиться вперед і вправо ровера.
static const uint8_t COMPASS_ORIENT_DEFAULT = 0;
static const uint8_t COMPASS_ORIENT_MAX = 11;
uint8_t compassOrientation = COMPASS_ORIENT_DEFAULT;

// MPU-6050 для PITCH / ROLL.
bool mpuOk = false;
uint32_t mpuLastReadMs = 0;
uint32_t mpuGoodReads = 0;
uint32_t mpuBadReads = 0;
float mpuAccX = 0.0f;
float mpuAccY = 0.0f;
float mpuAccZ = 0.0f;
float mpuPitchDeg = 0.0f;
float mpuRollDeg = 0.0f;
float mpuRawPitchDeg = 0.0f;
float mpuRawRollDeg = 0.0f;
float mpuPitchOffsetDeg = 0.0f;
float mpuRollOffsetDeg = 0.0f;
static const uint32_t MPU_UPDATE_MS = 20;  // 50 Гц
static const float MPU_ATT_ALPHA = 0.12f;  // згладжування акселерометра

bool webControlWasActive = false;  // попередній стан WEB heartbeat
bool remoteTx12Enabled = false;    // дозвіл приймати зовнішній TX12 bridge
bool webControlSourceTx12 = false; // поточний /webcontrol прийшов від TX12 bridge

#if SPEED_SENSOR_ENABLED
void IRAM_ATTR speedISR() {
  speedPulses++;
}
#endif


void setLowBatteryRelay(bool on) {
  lowBatteryRelayState = false;
#if LOW_BATTERY_RELAY_PIN >= 0
  lowBatteryRelayState = on;
  digitalWrite(LOW_BATTERY_RELAY_PIN, LOW_BATTERY_RELAY_ACTIVE_LOW ? !on : on);
#endif
}

void setLowBattery2Relay(bool on) {
  lowBattery2RelayState = false;
#if LOW_BATTERY2_RELAY_PIN >= 0
  lowBattery2RelayState = on;
  digitalWrite(LOW_BATTERY2_RELAY_PIN, LOW_BATTERY2_RELAY_ACTIVE_LOW ? !on : on);
#endif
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

float calcBatteryPercent(float voltage) {
  float pct = (voltage - BATTERY_PERCENT_MIN_V) * 100.0f / (BATTERY_PERCENT_MAX_V - BATTERY_PERCENT_MIN_V);
  return constrain(pct, 0.0f, 100.0f);
}

float calcBattery2Percent(float voltage) {
  float pct = (voltage - BATTERY2_PERCENT_MIN_V) * 100.0f / (BATTERY2_PERCENT_MAX_V - BATTERY2_PERCENT_MIN_V);
  return constrain(pct, 0.0f, 100.0f);
}

void updateBatteryMonitor() {
  uint32_t now = millis();
  if (now - lastBatteryCalcMs < 200) return;
  lastBatteryCalcMs = now;

  uint32_t sum = 0;
  uint32_t sum2 = 0;
  const uint8_t samples = 16;
  for (uint8_t i = 0; i < samples; i++) {
    sum += analogRead(BATTERY_ADC_PIN);
    sum2 += analogRead(BATTERY2_ADC_PIN);
  }

  float adcRaw = (float)sum / (float)samples;
  batteryAdcVoltage = adcRaw * BATTERY_ADC_REF_V / 4095.0f;
  batteryVoltageRaw = batteryAdcVoltage * BATTERY_DIVIDER_K;
  float newBatteryVoltage = batteryVoltageRaw * batteryCalFactor;

  float adc2Raw = (float)sum2 / (float)samples;
  battery2AdcVoltage = adc2Raw * BATTERY2_ADC_REF_V / 4095.0f;
  battery2VoltageRaw = battery2AdcVoltage * BATTERY2_DIVIDER_K;
  float newBattery2Voltage = battery2VoltageRaw;

  // Програмне згладжування, щоб напруга в інтерфейсі не стрибала від шуму ADC.
  if (batteryVoltage < 1.0f) {
    batteryVoltage = newBatteryVoltage;
  } else {
    batteryVoltage = batteryVoltage * (1.0f - BATTERY_FILTER_ALPHA) + newBatteryVoltage * BATTERY_FILTER_ALPHA;
  }

  if (battery2Voltage < 1.0f) {
    battery2Voltage = newBattery2Voltage;
  } else {
    battery2Voltage = battery2Voltage * (1.0f - BATTERY2_FILTER_ALPHA) + newBattery2Voltage * BATTERY2_FILTER_ALPHA;
  }

  batteryPercent = calcBatteryPercent(batteryVoltage);
  battery2Percent = calcBattery2Percent(battery2Voltage);

  // Гістерезис першої батареї. Реле першої батареї може бути вимкнене через LOW_BATTERY_RELAY_PIN = -1.
  if (batteryVoltage > 1.0f) {
    if (!batteryLow && batteryVoltage < BATTERY_LOW_THRESHOLD_V) {
      batteryLow = true;
      logf("LOW BAT1 ON: %.2f V", batteryVoltage);
    } else if (batteryLow && batteryVoltage > BATTERY_LOW_RELEASE_V) {
      batteryLow = false;
      logf("LOW BAT1 OFF: %.2f V", batteryVoltage);
    }
  } else {
    batteryLow = false;
  }

  // Гістерезис другої батареї: нижче 20.00 В — вмикаємо реле GPIO13,
  // вище 20.20 В — вимикаємо, між порогами залишаємо попередній стан.
  if (battery2Voltage > 1.0f) {
    if (!battery2Low && battery2Voltage < BATTERY2_LOW_THRESHOLD_V) {
      battery2Low = true;
      logf("LOW BAT2 ON: %.2f V", battery2Voltage);
    } else if (battery2Low && battery2Voltage > BATTERY2_LOW_RELEASE_V) {
      battery2Low = false;
      logf("LOW BAT2 OFF: %.2f V", battery2Voltage);
    }
  } else {
    battery2Low = false;
  }

  setLowBatteryRelay(batteryLow);
  setLowBattery2Relay(battery2Low);
}

bool ads1015WriteReg16(uint8_t reg, uint16_t value) {
  i2c_cmd_handle_t cmd = i2c_cmd_link_create();
  if (!cmd) return false;

  i2c_master_start(cmd);
  i2c_master_write_byte(cmd, (ADS1015_ADDR << 1) | I2C_MASTER_WRITE, true);
  i2c_master_write_byte(cmd, reg, true);
  i2c_master_write_byte(cmd, (uint8_t)(value >> 8), true);
  i2c_master_write_byte(cmd, (uint8_t)(value & 0xFF), true);
  i2c_master_stop(cmd);

  esp_err_t err = i2c_master_cmd_begin(MPU6050_I2C_PORT, cmd, pdMS_TO_TICKS(ADS1015_I2C_TIMEOUT_MS));
  i2c_cmd_link_delete(cmd);
  return err == ESP_OK;
}

bool ads1015ReadReg16(uint8_t reg, uint16_t &value) {
  uint8_t b[2] = {0, 0};
  i2c_cmd_handle_t cmd = i2c_cmd_link_create();
  if (!cmd) return false;

  i2c_master_start(cmd);
  i2c_master_write_byte(cmd, (ADS1015_ADDR << 1) | I2C_MASTER_WRITE, true);
  i2c_master_write_byte(cmd, reg, true);
  i2c_master_start(cmd);
  i2c_master_write_byte(cmd, (ADS1015_ADDR << 1) | I2C_MASTER_READ, true);
  i2c_master_read(cmd, b, 1, I2C_MASTER_ACK);
  i2c_master_read_byte(cmd, b + 1, I2C_MASTER_NACK);
  i2c_master_stop(cmd);

  esp_err_t err = i2c_master_cmd_begin(MPU6050_I2C_PORT, cmd, pdMS_TO_TICKS(ADS1015_I2C_TIMEOUT_MS));
  i2c_cmd_link_delete(cmd);
  if (err != ESP_OK) return false;

  value = ((uint16_t)b[0] << 8) | b[1];
  return true;
}

bool ads1015ReadA0(float &voltage, int16_t &raw12) {
  // ADS1015 config:
  // OS=1, MUX=A0-GND, PGA=+/-1.024V, continuous mode, DR=1600SPS, comparator disabled.
  static const uint16_t ADS1015_REG_CONVERSION = 0x00;
  static const uint16_t ADS1015_REG_CONFIG     = 0x01;
  static const uint16_t ADS1015_CONFIG_A0_1V024_CONT = 0xC683;

  if (!ads1015WriteReg16(ADS1015_REG_CONFIG, ADS1015_CONFIG_A0_1V024_CONT)) {
    return false;
  }

  // At 1600SPS conversion time is below 1 ms. 2 ms gives margin and is called only once per second.
  delay(2);

  uint16_t reg = 0;
  if (!ads1015ReadReg16(ADS1015_REG_CONVERSION, reg)) {
    return false;
  }

  raw12 = ((int16_t)reg) >> 4; // ADS1015 12-bit value is left-justified in the 16-bit register.
  voltage = (float)raw12 * ADS1015_PGA_1V024_LSB_V;
  if (voltage < 0.0f) voltage = 0.0f;
  return true;
}

void fuelSetDisconnected() {
  if (fuelAds1015Ok) {
    logf("ADS1015 fuel lost on I2C addr=0x%02X", ADS1015_ADDR);
  }
  fuelAds1015Ok = false;
  fuelSensorOpen = false;
  fuelSensorShort = false;
  fuelFilterReady = false;
  fuelAdcVoltage = 0.0f;
  fuelSenderOhm = 0.0f;
  fuelPercentRaw = 0.0f;
  fuelPercent = 0.0f;
  fuelAdsRaw = 0;
}

float calcFuelPercentFromResistance(float ohm) {
  float pct = (FUEL_EMPTY_OHM - ohm) * 100.0f / (FUEL_EMPTY_OHM - FUEL_FULL_OHM);
  return constrain(pct, 0.0f, 100.0f);
}

void setupAds1015Fuel() {
  float v = 0.0f;
  int16_t raw = 0;
  if (ads1015ReadA0(v, raw)) {
    fuelAds1015Ok = true;
    fuelLastGoodMs = millis();
    fuelAdcVoltage = v;
    fuelAdsRaw = raw;
    logf("ADS1015 fuel started: addr=0x%02X A0=%.4f V raw=%d pullup=%.0f Ohm", ADS1015_ADDR, fuelAdcVoltage, fuelAdsRaw, FUEL_PULLUP_OHM);
  } else {
    fuelSetDisconnected();
    logf("ADS1015 fuel not found: addr=0x%02X", ADS1015_ADDR);
  }
}

void updateFuelMonitor() {
  uint32_t now = millis();
  if (now - fuelLastReadMs < FUEL_UPDATE_MS) return;
  fuelLastReadMs = now;

  float v = 0.0f;
  int16_t raw = 0;
  if (!ads1015ReadA0(v, raw)) {
    fuelBadReads++;
    fuelSetDisconnected();
    return;
  }

  if (!fuelAds1015Ok) {
    logf("ADS1015 fuel restored on I2C addr=0x%02X", ADS1015_ADDR);
  }

  bool wasOpen = fuelSensorOpen;
  bool wasShort = fuelSensorShort;

  fuelAds1015Ok = true;
  fuelGoodReads++;
  fuelLastGoodMs = now;
  fuelAdcVoltage = v;
  fuelAdsRaw = raw;
  fuelSensorOpen = false;
  fuelSensorShort = false;

  float denom = FUEL_PULLUP_V - fuelAdcVoltage;
  if (denom <= 0.010f) {
    fuelSenderOhm = 9999.0f;
  } else {
    fuelSenderOhm = FUEL_PULLUP_OHM * fuelAdcVoltage / denom;
    fuelSenderOhm = constrain(fuelSenderOhm, 0.0f, 9999.0f);
  }

  // Separate sender faults from ADS1015/I2C fault:
  //   - open sender/wire: A0 is pulled up, ADS1015 saturates near full-scale on +/-1.024V range;
  //   - short to GND: A0 is almost zero, calculated sender resistance is near zero.
  if (raw >= FUEL_ADS_OPEN_RAW_MIN || fuelSenderOhm >= FUEL_SENSOR_OPEN_OHM) {
    fuelSensorOpen = true;
    fuelPercentRaw = 0.0f;
    fuelPercent = 0.0f;
    fuelFilterReady = false;
    if (!wasOpen) {
      logf("FUEL sender OPEN: raw=%d A0=%.4f V R=%.1f Ohm", fuelAdsRaw, fuelAdcVoltage, fuelSenderOhm);
    }
    return;
  }

  if (fuelSenderOhm <= FUEL_SENSOR_SHORT_OHM) {
    fuelSensorShort = true;
    fuelPercentRaw = 0.0f;
    fuelPercent = 0.0f;
    fuelFilterReady = false;
    if (!wasShort) {
      logf("FUEL sender SHORT to GND: raw=%d A0=%.4f V R=%.1f Ohm", fuelAdsRaw, fuelAdcVoltage, fuelSenderOhm);
    }
    return;
  }

  if (wasOpen || wasShort) {
    logf("FUEL sender OK restored: raw=%d A0=%.4f V R=%.1f Ohm", fuelAdsRaw, fuelAdcVoltage, fuelSenderOhm);
  }

  fuelPercentRaw = calcFuelPercentFromResistance(fuelSenderOhm);

  if (!fuelFilterReady) {
    fuelPercent = fuelPercentRaw;
    fuelFilterReady = true;
  } else {
    fuelPercent = fuelPercent * (1.0f - FUEL_FILTER_ALPHA) + fuelPercentRaw * FUEL_FILTER_ALPHA;
  }

  fuelPercent = constrain(fuelPercent, 0.0f, 100.0f);
}

void loadOdometer() {
  prefs.begin("quadrc", true);
  odometerTotalKm = prefs.getDouble("odoKm", 0.0);
  prefs.end();

  if (!isfinite(odometerTotalKm) || odometerTotalKm < 0.0 || odometerTotalKm > 1000000.0) {
    odometerTotalKm = 0.0;
  }
  odometerSessionKm = 0.0;
  odometerLastSavedKm = odometerTotalKm;
  odometerLastSaveMs = millis();
  odometerDirty = false;
}

void saveOdometer(bool force) {
  uint32_t now = millis();
  if (!force && !odometerDirty) return;
  if (!force && (now - odometerLastSaveMs < ODOMETER_SAVE_INTERVAL_MS) &&
      (fabs(odometerTotalKm - odometerLastSavedKm) < ODOMETER_SAVE_DELTA_KM)) {
    return;
  }

  prefs.begin("quadrc", false);
  prefs.putDouble("odoKm", odometerTotalKm);
  prefs.end();

  odometerLastSavedKm = odometerTotalKm;
  odometerLastSaveMs = now;
  odometerDirty = false;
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
  float wheelMeters = ((float)cfg.wheelCircumferenceMm / 1000.0f);
  speedKmh = rps * wheelMeters * 3.6f;

  if (dp > 0) {
    double distKm = ((double)dp / (double)pulsesPerRev) * ((double)cfg.wheelCircumferenceMm / 1000000.0);
    if (isfinite(distKm) && distKm > 0.0 && distKm < 1.0) {
      odometerSessionKm += distKm;
      odometerTotalKm += distKm;
      odometerDirty = true;
    }
  }
  saveOdometer(false);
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




bool webControlAlive() {
  return webControlEnabled && ((millis() - webControlLastMs) <= WEB_CONTROL_TIMEOUT_MS);
}

bool webControlActive() {
  // WEB ON / Remote TX12 ON фіксує джерело керування WEB до явного WEB OFF/TX12 OFF.
  // Втрата heartbeat більше не перемикає контролер назад на CRSF.
  return webControlEnabled;
}

String webControlSourceName() {
  if (!webControlActive()) return "CRSF";
  return webControlSourceTx12 ? "TX12" : "WEB";
}

void resetWebControlState() {
  webControlEnabled = false;
  webControlWasActive = false;
  webControlLastMs = 0;
  webThrottle = 0.0f;
  webBrake = 0.0f;
  webSteer = 0.0f;
  webGear = 0;
  webArm = false;
  webStop = false;
  webIgnition = false;
  webStarter = false;
  webLight = false;
  webControlSourceTx12 = false;
}

void handleWebHeartbeat(bool webAliveNow) {
  if (!webControlEnabled) {
    webControlWasActive = false;
    return;
  }

  if (webControlWasActive && !webAliveNow) {
    // WEB-пакети зникли: рух зупиняємо, але джерело керування
    // залишається WEB. Передачу, запалювання і світло не змінюємо.
    webThrottle = 0.0f;
    webBrake = 0.0f;
    webSteer = 0.0f;
    webStarter = false;
    logf("WEB CONTROL LOST -> neutral outputs, source remains WEB");
  }

  webControlWasActive = webAliveNow;
}

void updateRelaysFromWeb(bool webAliveNow) {
  if (webAliveNow) {
    ignitionRelayOn = webArm && !stopActive && webIgnition;
    starterRelayOn = webArm && !stopActive && ignitionRelayOn && webStarter;
    lightRelayOn = webLight;

    setRelay(RELAY_IGNITION_PIN, cfg.relayIgnitionActiveLow, ignitionRelayOn);
    setRelay(RELAY_STARTER_PIN, cfg.relayStarterActiveLow, starterRelayOn);
    setRelay(RELAY_LIGHT_PIN, cfg.relayLightActiveLow, lightRelayOn);
    return;
  }

  // При втраті WEB heartbeat стартер гарантовано OFF.
  // Запалювання і світло залишаються у попередньому стані.
  starterRelayOn = false;
  setRelay(RELAY_STARTER_PIN, cfg.relayStarterActiveLow, false);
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
  bool selectorIgn = false;
  bool selectorLight = false;
  ignitionLightFromSelector(cfg.ignition, selectorIgn, selectorLight);

  // CH6 selector:
  // LOW    -> ignition OFF, light OFF
  // MIDDLE -> ignition ON, light OFF
  // HIGH   -> ignition ON, light ON
  ignitionRelayOn = crsfOkNow && armed && !stopActive && selectorIgn;

  // CH10 starter button. Works only while held and only with ignition ON + ARM.
  starterRelayOn = crsfOkNow && armed && !stopActive && ignitionRelayOn && readSwitchHigh(cfg.starter);

  // Light is also from CH6 selector HIGH.
  lightRelayOn = crsfOkNow && armed && !stopActive && selectorLight;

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
  bool webOk = webControlAlive();
  bool useWeb = webControlActive();

  autoReturnRecordBreadcrumb(true); // breadcrumbs пишем всегда, независимо от связи и включения AUTO RETURN
  autoReturnUpdate(crsfOk, webOk);
  bool useAutoReturn = autoReturnDriving();
  bool autoReturnWaiting = (autoReturnState == AUTO_RETURN_WAIT_LINK);

  updateMissionNavigation();
  bool useMission = missionRunning && !useAutoReturn && !autoReturnWaiting;

  handleWebHeartbeat(webOk);

  if (useAutoReturn) {
    armed = true;
    stopActive = false;
    channelFailsafeActive = false;
    channelFailsafeTripChannel = -1;
    channelFailsafeTripValue = 0;
    safeMode = false;
  } else if (useMission) {
    armed = true;
    stopActive = webStop;
    channelFailsafeActive = false;
    channelFailsafeTripChannel = -1;
    channelFailsafeTripValue = 0;
    if (stopActive) missionApplyPause(true, "STOP");
    safeMode = stopActive;
  } else if (useWeb) {
    armed = webArm;

    // STOP removed from RC/TX12 channels. WEB STOP remains as an explicit internal handler.
    stopActive = webStop;

    channelFailsafeActive = false;
    channelFailsafeTripChannel = -1;
    channelFailsafeTripValue = 0;
    safeMode = (!armed) || stopActive;
  } else {
    armed = crsfOk && readSwitchHigh(cfg.arm);
    stopActive = false;
    channelFailsafeActive = crsfOk && evaluateChannelFailsafe(channelFailsafeTripChannel, channelFailsafeTripValue);
    safeMode = (!crsfOk) || (!armed) || stopActive || channelFailsafeActive;
  }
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
    const char *srcName = useAutoReturn ? "RETURN" : (useMission ? "MISSION" : (useWeb ? "WEB" : "CRSF"));
    float steerForLog = useAutoReturn ? autoReturnCmdSteer : (useMission ? missionCmdSteer : (useWeb ? webSteer : normalizeSigned(cfg.steering)));
    logf("HB src=%s webOk=%d ch3=%u ch4=%u ch10=%u srvT=%u srvB=%u srvG=%u steer=%u target=%u safe=%d ar=%s", srcName, webOk, crsf.us[2], crsf.us[3], crsf.us[9], currentServoThrottleUs, currentServoBrakeUs, currentServoGearUs, analogRead(STEER_HALL_PIN), steeringTargetAdc(steerForLog), safeMode, autoReturnStateName().c_str());
  }

  if (!useAutoReturn && !useMission && !useWeb && !crsfOk) {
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
    if (useMission) missionApplyPause(true, stopActive ? "STOP" : "disarmed");
    channelFailsafeTripChannel = -1;
    channelFailsafeTripValue = 0;
    // Свідоме вимкнення ARM або STOP: вимикаємо всі реле.
    applyFailsafeOutputs();
    allRelaysOff();
    return;
  }

  float throttle = 0.0f;
  float brake = 0.0f;
  float steer = 0.0f;
  int8_t gear = 0;

  if (useAutoReturn) {
    throttle = constrain(autoReturnCmdThrottle, 0.0f, 0.60f);
    brake = constrain(autoReturnCmdBrake, 0.0f, 1.0f);
    steer = constrain(autoReturnCmdSteer, -1.0f, 1.0f);
    gear = autoReturnCmdGear;
  } else if (useMission) {
    throttle = missionPaused ? 0.0f : constrain(missionCmdThrottle, 0.0f, 0.60f);
    brake = missionPaused ? 0.0f : constrain(missionCmdBrake, 0.0f, 1.0f);
    steer = missionPaused ? 0.0f : constrain(missionCmdSteer, -1.0f, 1.0f);
    gear = missionCmdGear;
  } else if (useWeb) {
    updateRelaysFromWeb(webOk);
    throttle = constrain(webThrottle, 0.0f, 1.0f);
    brake = constrain(webBrake, 0.0f, 1.0f);
    steer = constrain(webSteer, -1.0f, 1.0f);
    gear = webGear;
  } else {
    updateRelays(crsfOk);

    // CH3 is a centered analog stick:
    // upper half -> proportional throttle, lower half -> proportional brake.
    // Use physical CRSF CH3 directly so brake cannot be accidentally taken from a saved two-position switch mapping.
    splitCrsfCh3ThrottleBrake(throttle, brake);
    steer = normalizeSigned(cfg.steering);
    gear = readThreePosition(cfg.gear);
  }

  currentThrottleCmd01 = throttle;
  currentBrakeCmd01 = brake;

  uint16_t outThrottleUs = (cfg.throttleInputMode == SERVO_INPUT_MODE_CENTER_TO_EDGE)
                             ? mapServoFromCenter(cfg.servoThrottle, throttle)
                             : (cfg.throttleInputMode == SERVO_INPUT_MODE_ONE_SIDED_MIN_TO_MAX)
                                 ? mapServoMinToMax(cfg.servoThrottle, throttle)
                                 : mapServoViaCenter(cfg.servoThrottle, throttle);
  // v11.91: brake force is proportional.
  // Stick below throttle center gives brake = 0.0..1.0,
  // then brake servo follows minUs..maxUs continuously.
  uint16_t outBrakeUs = mapServoMinToMax(cfg.servoBrake, brake);

  writeServoUs(CH_SERVO_THROTTLE, outThrottleUs);
  writeServoUs(CH_SERVO_BRAKE, outBrakeUs);
  writeServoUs(CH_SERVO_GEAR, gearToServoUsByMode(gear));

  controlSteering(true, steer);
}




// ===================== COMPASS CALIBRATION =====================

float normalizeDeg360(float a) {
  while (a < 0.0f) a += 360.0f;
  while (a >= 360.0f) a -= 360.0f;
  return a;
}

const char *compassOrientationName(uint8_t orient) {
  switch (orient) {
    case 0:  return "стрілка вперед: X вперед, Y вправо";
    case 1:  return "стрілка назад: -X вперед, -Y вправо";
    case 2:  return "стрілка праворуч: Y вперед, -X вправо";
    case 3:  return "стрілка ліворуч: -Y вперед, X вправо";
    case 4:  return "стрілка вниз: Z вперед, Y вправо";
    case 5:  return "стрілка вниз: Z вперед, -Y вправо";
    case 6:  return "стрілка вниз: -Z вперед, Y вправо";
    case 7:  return "стрілка вниз: -Z вперед, -Y вправо";
    case 8:  return "стрілка вниз: Y вперед, Z вправо";
    case 9:  return "стрілка вниз: Y вперед, -Z вправо";
    case 10: return "стрілка вниз: -Y вперед, Z вправо";
    case 11: return "стрілка вниз: -Y вперед, -Z вправо";
    default: return "невідома орієнтація";
  }
}

int8_t compassForwardAxis(uint8_t orient) {
  switch (orient) {
    case 1: return -1;  // -X
    case 2: return  2;  // +Y
    case 3: return -2;  // -Y
    case 4: return  3;  // +Z
    case 5: return  3;  // +Z
    case 6: return -3;  // -Z
    case 7: return -3;  // -Z
    case 8: return  2;  // +Y
    case 9: return  2;  // +Y
    case 10:return -2;  // -Y
    case 11:return -2;  // -Y
    default:return  1;  // +X
  }
}

int8_t compassRightAxis(uint8_t orient) {
  switch (orient) {
    case 1: return -2;  // -Y
    case 2: return -1;  // -X
    case 3: return  1;  // +X
    case 4: return  2;  // +Y
    case 5: return -2;  // -Y
    case 6: return  2;  // +Y
    case 7: return -2;  // -Y
    case 8: return  3;  // +Z
    case 9: return -3;  // -Z
    case 10:return  3;  // +Z
    case 11:return -3;  // -Z
    default:return  2;  // +Y
  }
}

float compassAxisValue(int8_t axis, float x, float y, float z) {
  switch (axis) {
    case  1: return x;
    case -1: return -x;
    case  2: return y;
    case -2: return -y;
    case  3: return z;
    case -3: return -z;
    default: return 0.0f;
  }
}

float compassAxisRange(int8_t axis, float rangeX, float rangeY, float rangeZ) {
  switch (abs(axis)) {
    case 1: return rangeX;
    case 2: return rangeY;
    case 3: return rangeZ;
    default: return 0.0f;
  }
}

void loadCompassCalibration() {
  prefs.begin("quadrc", true);
  compassOffsetX = prefs.getFloat("cmpOffX", 0.0f);
  compassOffsetY = prefs.getFloat("cmpOffY", 0.0f);
  compassOffsetZ = prefs.getFloat("cmpOffZ", 0.0f);
  compassScaleX = prefs.getFloat("cmpScX", 1.0f);
  compassScaleY = prefs.getFloat("cmpScY", 1.0f);
  compassScaleZ = prefs.getFloat("cmpScZ", 1.0f);
  compassHeadingOffsetDeg = prefs.getFloat("cmpHdgOff", 0.0f);
  compassOrientation = prefs.getUChar("cmpOrient", COMPASS_ORIENT_DEFAULT);
  prefs.end();

  if (!isfinite(compassOffsetX)) compassOffsetX = 0.0f;
  if (!isfinite(compassOffsetY)) compassOffsetY = 0.0f;
  if (!isfinite(compassOffsetZ)) compassOffsetZ = 0.0f;

  if (!isfinite(compassScaleX) || compassScaleX < 0.10f || compassScaleX > 10.0f) compassScaleX = 1.0f;
  if (!isfinite(compassScaleY) || compassScaleY < 0.10f || compassScaleY > 10.0f) compassScaleY = 1.0f;
  if (!isfinite(compassScaleZ) || compassScaleZ < 0.10f || compassScaleZ > 10.0f) compassScaleZ = 1.0f;

  if (!isfinite(compassHeadingOffsetDeg) || compassHeadingOffsetDeg < -360.0f || compassHeadingOffsetDeg > 360.0f) {
    compassHeadingOffsetDeg = 0.0f;
  }
  compassHeadingOffsetDeg = normalizeDeg360(compassHeadingOffsetDeg);

  if (compassOrientation > COMPASS_ORIENT_MAX) {
    compassOrientation = COMPASS_ORIENT_DEFAULT;
  }
}

void saveCompassCalibration() {
  prefs.begin("quadrc", false);
  prefs.putFloat("cmpOffX", compassOffsetX);
  prefs.putFloat("cmpOffY", compassOffsetY);
  prefs.putFloat("cmpOffZ", compassOffsetZ);
  prefs.putFloat("cmpScX", compassScaleX);
  prefs.putFloat("cmpScY", compassScaleY);
  prefs.putFloat("cmpScZ", compassScaleZ);
  prefs.putFloat("cmpHdgOff", compassHeadingOffsetDeg);
  prefs.putUChar("cmpOrient", compassOrientation);
  prefs.end();
}

void resetCompassCalibration() {
  compassOffsetX = 0.0f;
  compassOffsetY = 0.0f;
  compassOffsetZ = 0.0f;
  compassScaleX = 1.0f;
  compassScaleY = 1.0f;
  compassScaleZ = 1.0f;
  compassHeadingOffsetDeg = 0.0f;
  compassCalActive = false;
  compassCalHasSamples = false;
  compassCalSamples = 0;
  saveCompassCalibration();
}

float calcCalibratedHeading(float x, float y, float z) {
  float cx = (x - compassOffsetX) * compassScaleX;
  float cy = (y - compassOffsetY) * compassScaleY;
  float cz = (z - compassOffsetZ) * compassScaleZ;

  float forwardMag = compassAxisValue(compassForwardAxis(compassOrientation), cx, cy, cz);
  float rightMag = compassAxisValue(compassRightAxis(compassOrientation), cx, cy, cz);

  float h = atan2f(-rightMag, forwardMag) * 180.0f / PI;
  h = normalizeDeg360(h);
  h = normalizeDeg360(h + compassHeadingOffsetDeg);
  return h;
}

void updateCompassCalibrationSamples(float x, float y, float z) {
  if (!compassCalActive) return;

  if (!compassCalHasSamples) {
    compassMinX = compassMaxX = x;
    compassMinY = compassMaxY = y;
    compassMinZ = compassMaxZ = z;
    compassCalHasSamples = true;
    compassCalSamples = 1;
    return;
  }

  if (x < compassMinX) compassMinX = x;
  if (x > compassMaxX) compassMaxX = x;
  if (y < compassMinY) compassMinY = y;
  if (y > compassMaxY) compassMaxY = y;
  if (z < compassMinZ) compassMinZ = z;
  if (z > compassMaxZ) compassMaxZ = z;
  compassCalSamples++;
}

void handleCompassCalStart() {
  compassCalActive = true;
  compassCalHasSamples = false;
  compassCalSamples = 0;
  logf("Compass calibration started");
  server.sendHeader("Location", "/advanced_settings");
  server.send(303);
}

void handleCompassCalSave() {
  if (!compassCalHasSamples || compassCalSamples < 20) {
    server.send(503, "text/plain; charset=utf-8", "Недостатньо даних компаса для калібрування");
    return;
  }

  float rangeX = (compassMaxX - compassMinX) * 0.5f;
  float rangeY = (compassMaxY - compassMinY) * 0.5f;
  float rangeZ = (compassMaxZ - compassMinZ) * 0.5f;

  float rangeForward = compassAxisRange(compassForwardAxis(compassOrientation), rangeX, rangeY, rangeZ);
  float rangeRight = compassAxisRange(compassRightAxis(compassOrientation), rangeX, rangeY, rangeZ);

  if (rangeForward < 0.0001f || rangeRight < 0.0001f) {
    server.send(503, "text/plain; charset=utf-8", "Недостатній діапазон вибраних осей компаса. Перевірте орієнтацію компаса і проїдьте дугу/коло/вісімку.");
    return;
  }

  compassOffsetX = (compassMaxX + compassMinX) * 0.5f;
  compassOffsetY = (compassMaxY + compassMinY) * 0.5f;
  compassOffsetZ = (compassMaxZ + compassMinZ) * 0.5f;

  // Масштабування робиться відносно двох осей, які вибрані як горизонтальні
  // для поточного монтажу компаса. Це важливо для монтажу стрілкою вниз,
  // де курс може рахуватися не з X/Y, а з Y/Z або Z/Y.
  float avgRangeHeading = (rangeForward + rangeRight) * 0.5f;
  compassScaleX = (rangeX > 0.0001f) ? (avgRangeHeading / rangeX) : 1.0f;
  compassScaleY = (rangeY > 0.0001f) ? (avgRangeHeading / rangeY) : 1.0f;
  compassScaleZ = (rangeZ > 0.0001f) ? (avgRangeHeading / rangeZ) : 1.0f;

  if (!isfinite(compassScaleX) || compassScaleX < 0.10f || compassScaleX > 10.0f) compassScaleX = 1.0f;
  if (!isfinite(compassScaleY) || compassScaleY < 0.10f || compassScaleY > 10.0f) compassScaleY = 1.0f;
  if (!isfinite(compassScaleZ) || compassScaleZ < 0.10f || compassScaleZ > 10.0f) compassScaleZ = 1.0f;

  compassCalActive = false;
  saveCompassCalibration();

  canCompassHeadingDeg = calcCalibratedHeading(canMagX, canMagY, canMagZ);

  logf("Compass calibration saved: samples=%lu off=%.5f/%.5f/%.5f scale=%.3f/%.3f/%.3f",
       (unsigned long)compassCalSamples,
       compassOffsetX, compassOffsetY, compassOffsetZ,
       compassScaleX, compassScaleY, compassScaleZ);

  server.sendHeader("Location", "/advanced_settings");
  server.send(303);
}

void handleCompassCalReset() {
  resetCompassCalibration();
  logf("Compass calibration reset");
  server.sendHeader("Location", "/advanced_settings");
  server.send(303);
}

void handleCompassHeadingSet() {
  if (!server.hasArg("actual_hdg")) {
    server.send(400, "text/plain; charset=utf-8", "Немає actual_hdg");
    return;
  }

  float actual = server.arg("actual_hdg").toFloat();
  if (!isfinite(actual) || actual < 0.0f || actual >= 360.0f) {
    server.send(400, "text/plain; charset=utf-8", "Курс має бути 0..359.9");
    return;
  }

  // Поточний heading без headingOffset, але вже з mag offset/scale.
  float oldOff = compassHeadingOffsetDeg;
  compassHeadingOffsetDeg = 0.0f;
  float measured = calcCalibratedHeading(canMagX, canMagY, canMagZ);
  compassHeadingOffsetDeg = normalizeDeg360(actual - measured);
  saveCompassCalibration();

  canCompassHeadingDeg = calcCalibratedHeading(canMagX, canMagY, canMagZ);

  logf("Compass heading offset set: actual=%.1f measured=%.1f oldOff=%.1f newOff=%.1f",
       actual, measured, oldOff, compassHeadingOffsetDeg);

  server.sendHeader("Location", "/advanced_settings");
  server.send(303);
}

void handleCompassOrientationSet() {
  if (!server.hasArg("orient")) {
    server.send(400, "text/plain; charset=utf-8", "Немає orient");
    return;
  }

  int v = server.arg("orient").toInt();
  if (v < 0 || v > COMPASS_ORIENT_MAX) {
    server.send(400, "text/plain; charset=utf-8", "Невірна орієнтація компаса");
    return;
  }

  uint8_t oldOrient = compassOrientation;
  compassOrientation = (uint8_t)v;
  compassHeadingOffsetDeg = 0.0f;  // після зміни осей старий heading offset вже не валідний
  saveCompassCalibration();
  canCompassHeadingDeg = calcCalibratedHeading(canMagX, canMagY, canMagZ);

  logf("Compass orientation set: old=%u new=%u (%s)",
       oldOrient, compassOrientation, compassOrientationName(compassOrientation));

  server.sendHeader("Location", "/advanced_settings");
  server.send(303);
}


// ===================== MPU-6050 ATTITUDE =====================

bool mpuWriteReg(uint8_t reg, uint8_t val) {
  i2c_cmd_handle_t cmd = i2c_cmd_link_create();
  if (!cmd) return false;

  i2c_master_start(cmd);
  i2c_master_write_byte(cmd, (MPU6050_ADDR << 1) | I2C_MASTER_WRITE, true);
  i2c_master_write_byte(cmd, reg, true);
  i2c_master_write_byte(cmd, val, true);
  i2c_master_stop(cmd);

  esp_err_t err = i2c_master_cmd_begin(MPU6050_I2C_PORT, cmd, pdMS_TO_TICKS(50));
  i2c_cmd_link_delete(cmd);
  return err == ESP_OK;
}

bool mpuReadRegs(uint8_t reg, uint8_t *buf, uint8_t len) {
  if (!buf || len == 0) return false;

  i2c_cmd_handle_t cmd = i2c_cmd_link_create();
  if (!cmd) return false;

  i2c_master_start(cmd);
  i2c_master_write_byte(cmd, (MPU6050_ADDR << 1) | I2C_MASTER_WRITE, true);
  i2c_master_write_byte(cmd, reg, true);
  i2c_master_start(cmd);
  i2c_master_write_byte(cmd, (MPU6050_ADDR << 1) | I2C_MASTER_READ, true);

  if (len > 1) {
    i2c_master_read(cmd, buf, len - 1, I2C_MASTER_ACK);
  }
  i2c_master_read_byte(cmd, buf + len - 1, I2C_MASTER_NACK);
  i2c_master_stop(cmd);

  esp_err_t err = i2c_master_cmd_begin(MPU6050_I2C_PORT, cmd, pdMS_TO_TICKS(50));
  i2c_cmd_link_delete(cmd);
  return err == ESP_OK;
}


void loadMpuCalibration() {
  prefs.begin("quadrc", true);
  mpuPitchOffsetDeg = prefs.getFloat("mpuPitOff", 0.0f);
  mpuRollOffsetDeg = prefs.getFloat("mpuRolOff", 0.0f);
  prefs.end();

  if (!isfinite(mpuPitchOffsetDeg) || mpuPitchOffsetDeg < -90.0f || mpuPitchOffsetDeg > 90.0f) {
    mpuPitchOffsetDeg = 0.0f;
  }
  if (!isfinite(mpuRollOffsetDeg) || mpuRollOffsetDeg < -180.0f || mpuRollOffsetDeg > 180.0f) {
    mpuRollOffsetDeg = 0.0f;
  }
}

void saveMpuCalibration() {
  prefs.begin("quadrc", false);
  prefs.putFloat("mpuPitOff", mpuPitchOffsetDeg);
  prefs.putFloat("mpuRolOff", mpuRollOffsetDeg);
  prefs.end();
}

void handleMpuCalibrate() {
  if (!mpuOk || mpuGoodReads < 5) {
    server.send(503, "text/plain; charset=utf-8", "MPU6050 ще не готовий");
    return;
  }

  mpuPitchOffsetDeg = mpuRawPitchDeg;
  mpuRollOffsetDeg = mpuRawRollDeg;
  saveMpuCalibration();

  logf("MPU6050 attitude calibrated: pitchOffset=%.2f rollOffset=%.2f", mpuPitchOffsetDeg, mpuRollOffsetDeg);
  server.sendHeader("Location", "/advanced_settings");
  server.send(303);
}

void setupMpu6050() {
  i2c_config_t conf = {};
  conf.mode = I2C_MODE_MASTER;
  conf.sda_io_num = (gpio_num_t)MPU6050_SDA_PIN;
  conf.scl_io_num = (gpio_num_t)MPU6050_SCL_PIN;
  conf.sda_pullup_en = GPIO_PULLUP_ENABLE;
  conf.scl_pullup_en = GPIO_PULLUP_ENABLE;
  conf.master.clk_speed = 400000;

  esp_err_t err = i2c_param_config(MPU6050_I2C_PORT, &conf);
  if (err != ESP_OK) {
    mpuOk = false;
    logf("MPU6050 i2c_param_config failed: %d", (int)err);
    return;
  }

  err = i2c_driver_install(MPU6050_I2C_PORT, I2C_MODE_MASTER, 0, 0, 0);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    mpuOk = false;
    logf("MPU6050 i2c_driver_install failed: %d", (int)err);
    return;
  }

  delay(20);

  bool ok = mpuWriteReg(0x6B, 0x00);  // PWR_MGMT_1: wake up
  delay(20);
  ok = ok && mpuWriteReg(0x1A, 0x03); // CONFIG: DLPF ~44 Hz
  ok = ok && mpuWriteReg(0x1B, 0x00); // GYRO_CONFIG: +/-250 deg/s
  ok = ok && mpuWriteReg(0x1C, 0x00); // ACCEL_CONFIG: +/-2g

  mpuOk = ok;
  if (mpuOk) {
    logf("MPU6050 started via IDF I2C: SDA=GPIO%d SCL=GPIO%d addr=0x%02X", MPU6050_SDA_PIN, MPU6050_SCL_PIN, MPU6050_ADDR);
  } else {
    logf("MPU6050 not found via IDF I2C: SDA=GPIO%d SCL=GPIO%d addr=0x%02X", MPU6050_SDA_PIN, MPU6050_SCL_PIN, MPU6050_ADDR);
  }
}

void updateMpu6050() {
  uint32_t now = millis();
  if (now - mpuLastReadMs < MPU_UPDATE_MS) return;
  mpuLastReadMs = now;

  uint8_t b[14];
  if (!mpuReadRegs(0x3B, b, sizeof(b))) {
    mpuBadReads++;
    if (mpuGoodReads == 0) mpuOk = false;
    return;
  }

  int16_t axRaw = (int16_t)(((uint16_t)b[0] << 8) | b[1]);
  int16_t ayRaw = (int16_t)(((uint16_t)b[2] << 8) | b[3]);
  int16_t azRaw = (int16_t)(((uint16_t)b[4] << 8) | b[5]);

  mpuAccX = (float)axRaw / 16384.0f;
  mpuAccY = (float)ayRaw / 16384.0f;
  mpuAccZ = (float)azRaw / 16384.0f;

  float rollAcc = atan2f(mpuAccY, mpuAccZ) * 180.0f / PI;
  float pitchAcc = atan2f(-mpuAccX, sqrtf(mpuAccY * mpuAccY + mpuAccZ * mpuAccZ)) * 180.0f / PI;

  if (!mpuOk || mpuGoodReads == 0) {
    mpuRawRollDeg = rollAcc;
    mpuRawPitchDeg = pitchAcc;
  } else {
    mpuRawRollDeg = mpuRawRollDeg * (1.0f - MPU_ATT_ALPHA) + rollAcc * MPU_ATT_ALPHA;
    mpuRawPitchDeg = mpuRawPitchDeg * (1.0f - MPU_ATT_ALPHA) + pitchAcc * MPU_ATT_ALPHA;
  }

  mpuRollDeg = mpuRawRollDeg - mpuRollOffsetDeg;
  mpuPitchDeg = -(mpuRawPitchDeg - mpuPitchOffsetDeg);  // invert PITCH direction

  mpuGoodReads++;
  mpuOk = true;
}


// ===================== CAN / DRONECAN COMPASS =====================

static const uint16_t UAVCAN_MSG_MAGNETIC_FIELD_STRENGTH2 = 1002;
static const uint16_t UAVCAN_MSG_MAGNETIC_FIELD_STRENGTH2_LEGACY_TEST = 1001;
static const uint16_t UAVCAN_MSG_MAGNETIC_FIELD_STRENGTH2_LEGACY_TEST2 = 102;
static const uint16_t UAVCAN_MSG_NODE_STATUS = 341;
static const uint16_t UAVCAN_MSG_DYNAMIC_NODE_ID_ALLOCATION = 1;
static const uint8_t UAVCAN_PRIORITY_LOW = 24;
static const uint8_t CAN_ALLOCATOR_NODE_ID = 1;
static const uint8_t CAN_COMPASS_ASSIGNED_NODE_ID = 125;

uint16_t canMsgTypeId(uint32_t extId) {
  return (uint16_t)((extId >> 8) & 0xFFFF);
}

uint8_t canSrcNodeId(uint32_t extId) {
  return (uint8_t)(extId & 0x7F);
}

uint8_t canServiceNotMessage(uint32_t extId) {
  return (uint8_t)((extId >> 7) & 0x01);
}

bool canTypeIsMag2(uint16_t typeId) {
  return typeId == UAVCAN_MSG_MAGNETIC_FIELD_STRENGTH2 || typeId == UAVCAN_MSG_MAGNETIC_FIELD_STRENGTH2_LEGACY_TEST || typeId == UAVCAN_MSG_MAGNETIC_FIELD_STRENGTH2_LEGACY_TEST2;
}

uint32_t makeUavcanMessageId(uint8_t priority, uint16_t dataTypeId, uint8_t sourceNodeId) {
  return ((uint32_t)(priority & 0x1F) << 24) | ((uint32_t)dataTypeId << 8) | (uint32_t)(sourceNodeId & 0x7F);
}


uint16_t uavcanCrcAddByte(uint16_t crc, uint8_t byte) {
  crc ^= (uint16_t)byte << 8;
  for (uint8_t i = 0; i < 8; i++) {
    crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
  }
  return crc;
}

uint16_t uavcanCrcAdd(uint16_t crc, const uint8_t *data, uint8_t len) {
  for (uint8_t i = 0; i < len; i++) crc = uavcanCrcAddByte(crc, data[i]);
  return crc;
}

uint16_t uavcanCrcSeedFromSignature(uint64_t signature) {
  uint16_t crc = 0xFFFF;
  for (uint8_t i = 0; i < 8; i++) {
    crc = uavcanCrcAddByte(crc, (uint8_t)((signature >> (8 * i)) & 0xFF));
  }
  return crc;
}

bool sendCanTransferExt(uint32_t id, const uint8_t *payload, uint8_t payloadLen, uint8_t &transferId, uint64_t dataTypeSignature) {
  if (!canCompassStarted) return false;

  if (payloadLen <= 7) {
    uint8_t frame[8] = {};
    for (uint8_t i = 0; i < payloadLen; i++) frame[i] = payload[i];
    frame[payloadLen] = 0xC0 | (transferId++ & 0x1F);
    return sendCanFrameExt(id, frame, payloadLen + 1);
  }

  uint8_t packet[32] = {};
  if (payloadLen + 2 > sizeof(packet)) return false;

  uint16_t crc = uavcanCrcSeedFromSignature(dataTypeSignature);
  crc = uavcanCrcAdd(crc, payload, payloadLen);

  packet[0] = (uint8_t)(crc & 0xFF);
  packet[1] = (uint8_t)((crc >> 8) & 0xFF);
  for (uint8_t i = 0; i < payloadLen; i++) packet[i + 2] = payload[i];

  uint8_t packetLen = payloadLen + 2;
  uint8_t offset = 0;
  bool toggle = false;
  uint8_t tid = transferId++ & 0x1F;
  bool ok = true;

  while (offset < packetLen) {
    uint8_t chunkLen = packetLen - offset;
    if (chunkLen > 7) chunkLen = 7;

    uint8_t frame[8] = {};
    for (uint8_t i = 0; i < chunkLen; i++) frame[i] = packet[offset + i];

    bool start = (offset == 0);
    bool end = (offset + chunkLen >= packetLen);
    uint8_t tail = (start ? 0x80 : 0x00) | (end ? 0x40 : 0x00) | (toggle ? 0x20 : 0x00) | tid;
    frame[chunkLen] = tail;

    if (!sendCanFrameExt(id, frame, chunkLen + 1)) ok = false;
    canAllocMultiRespFrames++;
    offset += chunkLen;
    toggle = !toggle;
  }

  return ok;
}

bool sendCanFrameExt(uint32_t id, const uint8_t *data, uint8_t len) {
  if (!canCompassStarted) return false;
  if (len > 8) len = 8;

  twai_message_t msg = {};
  msg.identifier = id;
  msg.flags = TWAI_MSG_FLAG_EXTD;
  msg.data_length_code = len;
  for (uint8_t i = 0; i < len; i++) msg.data[i] = data[i];

  esp_err_t err = twai_transmit(&msg, 0);
  if (err == ESP_OK) {
    canTxFrames++;
    canLastTxMs = millis();
    return true;
  }

  canTxFailed++;
  return false;
}

void sendDroneCanNodeStatus() {
  uint8_t data[8] = {};
  uint32_t uptime = millis() / 1000UL;

  data[0] = (uint8_t)(uptime & 0xFF);
  data[1] = (uint8_t)((uptime >> 8) & 0xFF);
  data[2] = (uint8_t)((uptime >> 16) & 0xFF);
  data[3] = (uint8_t)((uptime >> 24) & 0xFF);
  data[4] = 0;  // health OK, mode OPERATIONAL
  data[5] = 0;
  data[6] = 0;
  data[7] = 0xC0 | (canNodeStatusTransferId++ & 0x1F);  // single-frame tail byte

  sendCanFrameExt(makeUavcanMessageId(UAVCAN_PRIORITY_LOW, UAVCAN_MSG_NODE_STATUS, CAN_ALLOCATOR_NODE_ID), data, 8);
}

bool sendDroneCanAllocationResponse(const twai_message_t &req) {
  if (req.data_length_code < 3) return false;

  static const uint64_t UAVCAN_SIG_DYNAMIC_NODE_ID_ALLOCATION =
      0x0B2A812620A11D40ULL;

  // Payload без tail byte:
  // byte0 = preferred node ID + first_part_of_unique_id
  // byte1... = fragment unique ID.
  uint8_t reqPayloadLen = req.data_length_code - 1;
  if (reqPayloadLen < 2) return false;

  canAllocReqB0 = req.data[0];
  canAllocReqB1 = req.data[1];

  // DroneCAN/UAVCAN v0 serializes these fields into the first byte as:
  // bits 7..1 = node_id, bit 0 = first_part_of_unique_id.
  uint8_t requestedNodeId = (uint8_t)(req.data[0] >> 1U);
  canAllocRequestedNodeId = requestedNodeId;
  bool firstPart = (req.data[0] & 0x01U) != 0;
  uint8_t fragLen = reqPayloadLen - 1;
  uint32_t now = millis();

  // DroneCAN очікує послідовність 6 + 6 + 4 байти.
  uint8_t requestStage = 0;
  if (firstPart && fragLen == 6) {
    requestStage = 1;
  } else if (!firstPart && fragLen == 6) {
    requestStage = 2;
  } else if (!firstPart && fragLen == 4) {
    requestStage = 3;
  } else {
    canAllocStageMismatch++;
    return false;
  }

  // Якщо продовження не прийшло за 500 мс, попередній UID prefix
  // більше не можна використовувати.
  if (canAllocUidLen > 0 &&
      (uint32_t)(now - canAllocLastAcceptedMs) >
          CAN_ALLOC_FOLLOWUP_TIMEOUT_MS) {
    canAllocUidLen = 0;
    canAllocLastAcceptedStage = 0;
    canAllocTimeoutResets++;
  }

  // First-stage завжди починає новий обмін.
  if (requestStage == 1) {
    canAllocUidLen = 0;
    canAllocLastAcceptedStage = 0;
  }

  uint8_t expectedStage = 0;
  if (canAllocUidLen == 0) {
    expectedStage = 1;
  } else if (canAllocUidLen == 6) {
    expectedStage = 2;
  } else if (canAllocUidLen == 12) {
    expectedStage = 3;
  }

  // Не відповідаємо на обірваний stage 2/3.
  // Це дозволяє allocatee дочекатися нового request period
  // і знову почати коректно зі stage 1.
  if (requestStage != expectedStage) {
    canAllocStageMismatch++;
    return false;
  }

  if ((uint8_t)(canAllocUidLen + fragLen) > sizeof(canAllocUid)) {
    canAllocStageMismatch++;
    canAllocUidLen = 0;
    canAllocLastAcceptedStage = 0;
    return false;
  }

  for (uint8_t i = 0; i < fragLen; i++) {
    canAllocUid[canAllocUidLen++] = req.data[1 + i];
  }

  canAllocLastAcceptedMs = now;
  canAllocLastAcceptedStage = requestStage;

  uint8_t payload[17] = {};
  bool finalStage = (canAllocUidLen == 16);

  // У відповіді first_part_of_unique_id повинен бути 0.
  // node_id займає біти 7..1, тому ID 125 кодується як 125 << 1 = 250.
  // У проміжних відповідях node_id = 0.
  payload[0] = finalStage
                   ? (uint8_t)((CAN_COMPASS_ASSIGNED_NODE_ID & 0x7FU) << 1U)
                   : 0U;

  for (uint8_t i = 0; i < canAllocUidLen; i++) {
    payload[1 + i] = canAllocUid[i];
  }

  uint8_t outPayloadLen = 1 + canAllocUidLen;
  canAllocLastPayloadLen = outPayloadLen;
  canAllocRespB0 = payload[0];
  canAllocRespB1 = payload[1];

  bool ok = sendCanTransferExt(
      makeUavcanMessageId(
          UAVCAN_PRIORITY_LOW,
          UAVCAN_MSG_DYNAMIC_NODE_ID_ALLOCATION,
          CAN_ALLOCATOR_NODE_ID),
      payload,
      outPayloadLen,
      canAllocTransferId,
      UAVCAN_SIG_DYNAMIC_NODE_ID_ALLOCATION);

  if (ok) {
    canAllocRespFrames++;
  }

  // Після фінальної відповіді очищуємо робочий prefix.
  // Якщо відповідь загубиться, allocatee пізніше знову почне зі stage 1.
  if (finalStage) {
    canAllocUidLen = 0;
    canAllocLastAcceptedStage = 0;
  }

  return ok;
}

float halfToFloat(uint16_t h) {
  uint16_t h_exp = (h & 0x7C00u);
  uint16_t h_sig = (h & 0x03FFu);
  uint32_t f_sgn = ((uint32_t)h & 0x8000u) << 16;
  uint32_t f_exp;
  uint32_t f_sig;

  if (h_exp == 0) {
    if (h_sig == 0) {
      uint32_t f = f_sgn;
      float out;
      memcpy(&out, &f, sizeof(out));
      return out;
    }

    h_sig <<= 1;
    while ((h_sig & 0x0400u) == 0) {
      h_sig <<= 1;
      h_exp++;
    }
    f_exp = (uint32_t)(127 - 15 - h_exp) << 23;
    f_sig = ((uint32_t)(h_sig & 0x03FFu)) << 13;
  } else if (h_exp == 0x7C00u) {
    f_exp = 0xFFu << 23;
    f_sig = (uint32_t)h_sig << 13;
  } else {
    f_exp = (uint32_t)(((h_exp >> 10) + (127 - 15)) & 0xFFu) << 23;
    f_sig = (uint32_t)h_sig << 13;
  }

  uint32_t f = f_sgn | f_exp | f_sig;
  float out;
  memcpy(&out, &f, sizeof(out));
  return out;
}

float headingFromMag(float x, float y) {
  // Інверсія Y потрібна для поточного монтажу: раніше компас крутився у протилежний бік.
  float h = atan2f(-y, x) * 180.0f / PI;
  if (h < 0.0f) h += 360.0f;
  if (h >= 360.0f) h -= 360.0f;
  return h;
}

void setupCanCompass() {
  twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_PIN, CAN_RX_PIN, TWAI_MODE_NORMAL);
  twai_timing_config_t t_config = CAN_COMPASS_BITRATE;
  twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

  esp_err_t err = twai_driver_install(&g_config, &t_config, &f_config);
  canInstallErr = (int)err;
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    logf("CAN compass: twai_driver_install failed: %d", (int)err);
    canCompassStarted = false;
    return;
  }

  err = twai_start();
  canStartErr = (int)err;
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    logf("CAN compass: twai_start failed: %d", (int)err);
    canCompassStarted = false;
    return;
  }

  canCompassStarted = true;
  canLastNodeStatusMs = 0;
  logf("CAN compass started: TX=GPIO%d RX=GPIO%d 1Mbit, allocator node=%u, assigned compass node=%u", (int)CAN_TX_PIN, (int)CAN_RX_PIN, CAN_ALLOCATOR_NODE_ID, CAN_COMPASS_ASSIGNED_NODE_ID);
  sendDroneCanNodeStatus();
}

void parseDroneCanAllocationRequest(const twai_message_t &msg) {
  if (!(msg.flags & TWAI_MSG_FLAG_EXTD)) return;
  if (msg.data_length_code < 2) return;

  uint32_t id = msg.identifier;
  uint8_t src = canSrcNodeId(id);
  uint16_t typeId = canMsgTypeId(id);

  // Dynamic node allocation може приходити як звичайний message type 1,
  // або як anonymous transfer від node_id=0. У такому anonymous кадрі простий
  // canMsgTypeId() може показувати не 1, а наприклад 4809 через discriminator.
  bool normalAlloc = (!canServiceNotMessage(id) && typeId == UAVCAN_MSG_DYNAMIC_NODE_ID_ALLOCATION);
  bool anonymousAlloc = (!canServiceNotMessage(id) && src == 0);

  if (!normalAlloc && !anonymousAlloc) return;

  canAllocReqFrames++;
  if (sendDroneCanAllocationResponse(msg)) {
    static uint32_t lastAllocLogMs = 0;
    if (millis() - lastAllocLogMs > 1000) {
      lastAllocLogMs = millis();
      logf("CAN allocator: request seen type=%u src=%u, assigned node %u, req=%lu resp=%lu",
           typeId,
           src,
           CAN_COMPASS_ASSIGNED_NODE_ID,
           (unsigned long)canAllocReqFrames,
           (unsigned long)canAllocRespFrames);
    }
  }
}

void parseDroneCanMag2(const twai_message_t &msg) {
  if (!(msg.flags & TWAI_MSG_FLAG_EXTD)) return;

  uint32_t id = msg.identifier;
  if (canServiceNotMessage(id)) return;
  if (!canTypeIsMag2(canMsgTypeId(id))) return;
  if (msg.data_length_code < 8) return;

  // Single-frame UAVCAN v0: останній байт — tail byte, дані до нього.
  // MagneticFieldStrength2 очікується як sensor_id + 3 x float16.
  uint8_t payloadLen = msg.data_length_code - 1;
  if (payloadLen < 7) return;

  const uint8_t *p = msg.data;
  uint8_t sensorId = p[0];

  uint16_t hx = (uint16_t)p[1] | ((uint16_t)p[2] << 8);
  uint16_t hy = (uint16_t)p[3] | ((uint16_t)p[4] << 8);
  uint16_t hz = (uint16_t)p[5] | ((uint16_t)p[6] << 8);

  float x = halfToFloat(hx);
  float y = halfToFloat(hy);
  float z = halfToFloat(hz);

  if (!isfinite(x) || !isfinite(y) || !isfinite(z)) return;

  canMagX = x;
  canMagY = y;
  canMagZ = z;
  canCompassSensorId = sensorId;
  canCompassNodeId = canSrcNodeId(id);
  updateCompassCalibrationSamples(canMagX, canMagY, canMagZ);
  canCompassHeadingDeg = calcCalibratedHeading(canMagX, canMagY, canMagZ);
  canCompassLastMs = millis();
  canMagFrames++;
  canCompassSeen = true;
  canCompassOk = true;
}

void updateCanCompass() {
  canUpdateCalls++;

  twai_status_info_t st;
  if (twai_get_status_info(&st) == ESP_OK) {
    canBusState = (uint32_t)st.state;
    canMsgsToRx = st.msgs_to_rx;
    canMsgsToTx = st.msgs_to_tx;
    canTxFailed = st.tx_failed_count;
    canRxMissed = st.rx_missed_count;
    canBusError = st.bus_error_count;
    canArbLost = st.arb_lost_count;
  }

  if (!canCompassStarted) return;

  uint32_t now = millis();
  if (now - canLastNodeStatusMs >= 1000) {
    canLastNodeStatusMs = now;
    sendDroneCanNodeStatus();
  }

  twai_message_t msg;
  uint8_t count = 0;

  while (count < 24 && twai_receive(&msg, 0) == ESP_OK) {
    canRxFrames++;
    canLastRxMs = now;
    if (msg.flags & TWAI_MSG_FLAG_EXTD) {
      canLastId = msg.identifier;
      canLastTypeId = canMsgTypeId(msg.identifier);
      canLastSrcNodeId = canSrcNodeId(msg.identifier);
    } else {
      canLastId = msg.identifier;
      canLastTypeId = 0;
      canLastSrcNodeId = 0;
    }
    canLastDlc = msg.data_length_code;

    parseDroneCanAllocationRequest(msg);
    parseDroneCanMag2(msg);
    count++;
  }

  if (!canCompassSeen || (millis() - canCompassLastMs > CAN_COMPASS_TIMEOUT_MS)) {
    canCompassOk = false;
  }
}


// ===================== GPS / UBX-NAV-PVT =====================

void gpsChecksumAdd(uint8_t b) {
  gpsUbxCkA = gpsUbxCkA + b;
  gpsUbxCkB = gpsUbxCkB + gpsUbxCkA;
}

void setupGps() {
  GPSSerial.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  logf("GPS UART started: RX=GPIO%d TX=none baud=%d UBX NAV-PVT parser", GPS_RX_PIN, GPS_BAUD);
}

void updateGps() {
  uint16_t n = 0;
  while (GPSSerial.available() && n < 256) {
    uint8_t b = (uint8_t)GPSSerial.read();
    gps.bytes++;
    gpsProcessByte(b);
    n++;
  }
}

bool gpsProcessByte(uint8_t b) {
  switch (gpsUbxState) {
    case 0:
      if (b == 0xB5) gpsUbxState = 1;
      break;

    case 1:
      if (b == 0x62) {
        gpsUbxState = 2;
        gpsUbxCkA = 0;
        gpsUbxCkB = 0;
      } else {
        gpsUbxState = 0;
      }
      break;

    case 2:
      gpsUbxCls = b;
      gpsChecksumAdd(b);
      gpsUbxState = 3;
      break;

    case 3:
      gpsUbxId = b;
      gpsChecksumAdd(b);
      gpsUbxState = 4;
      break;

    case 4:
      gpsUbxLen = b;
      gpsChecksumAdd(b);
      gpsUbxState = 5;
      break;

    case 5:
      gpsUbxLen |= ((uint16_t)b << 8);
      gpsChecksumAdd(b);
      if (gpsUbxLen > GPS_UBX_MAX_PAYLOAD) {
        gpsUbxState = 0;
        gps.badFrames++;
      } else {
        gpsUbxPos = 0;
        gpsUbxState = gpsUbxLen ? 6 : 7;
      }
      break;

    case 6:
      gpsUbxPayload[gpsUbxPos++] = b;
      gpsChecksumAdd(b);
      if (gpsUbxPos >= gpsUbxLen) gpsUbxState = 7;
      break;

    case 7:
      if (b == gpsUbxCkA) {
        gpsUbxState = 8;
      } else {
        gpsUbxState = 0;
        gps.badFrames++;
      }
      break;

    case 8:
      if (b == gpsUbxCkB) {
        gpsHandleUbxFrame(gpsUbxCls, gpsUbxId, gpsUbxPayload, gpsUbxLen);
      } else {
        gps.badFrames++;
      }
      gpsUbxState = 0;
      break;

    default:
      gpsUbxState = 0;
      break;
  }

  return true;
}

void gpsHandleUbxFrame(uint8_t cls, uint8_t id, const uint8_t *payload, uint16_t len) {
  if (cls != 0x01 || id != 0x07) return;  // UBX-NAV-PVT
  if (len < 92) return;

  gps.iTOW = rdU32(payload + 0);
  gps.fixType = payload[20];
  uint8_t flags = payload[21];
  gps.numSV = payload[23];

  int32_t lon = rdI32(payload + 24);
  int32_t lat = rdI32(payload + 28);
  int32_t height = rdI32(payload + 32);
  int32_t gSpeed = rdI32(payload + 60);
  int32_t headMot = rdI32(payload + 64);

  gps.lon = (double)lon * 1e-7;
  gps.lat = (double)lat * 1e-7;
  gps.altM = (double)height / 1000.0;
  gps.gSpeedMS = (double)gSpeed / 1000.0;
  gps.headingDeg = (double)headMot * 1e-5;

  gps.fix = (gps.fixType >= 3) && (flags & 0x01);
  gps.valid = true;
  gps.goodPvt++;
  gps.lastPvtMs = millis();
}

String gpsJson() {
  String j;
  j.reserve(512);

  uint32_t age = gps.lastPvtMs ? (millis() - gps.lastPvtMs) : 999999UL;
  bool fresh = gps.valid && age < 3000;

  j += "{";
  j += "\"valid\":" + String(gps.valid ? "true" : "false") + ",";
  j += "\"fresh\":" + String(fresh ? "true" : "false") + ",";
  j += "\"fix\":" + String(gps.fix ? "true" : "false") + ",";
  j += "\"fixType\":" + String(gps.fixType) + ",";
  j += "\"numSV\":" + String(gps.numSV) + ",";
  j += "\"lat\":" + String(gps.lat, 7) + ",";
  j += "\"lon\":" + String(gps.lon, 7) + ",";
  j += "\"alt_m\":" + String(gps.altM, 1) + ",";
  j += "\"speed_ms\":" + String(gps.gSpeedMS, 2) + ",";
  j += "\"speed_kmh\":" + String(gps.gSpeedMS * 3.6, 2) + ",";
  j += "\"heading_deg\":" + String(gps.headingDeg, 1) + ",";
  j += "\"age_ms\":" + String(age) + ",";
  j += "\"good_pvt\":" + String(gps.goodPvt) + ",";
  j += "\"bad_frames\":" + String(gps.badFrames) + ",";
  j += "\"bytes\":" + String(gps.bytes);
  j += "}";
  return j;
}

void handleGpsJson() {
  server.send(200, "application/json; charset=utf-8", gpsJson());
}


// ===================== AUTO RETURN / BREADCRUMBS =====================

String autoReturnStateName() {
  switch (autoReturnState) {
    case AUTO_RETURN_IDLE: return "idle";
    case AUTO_RETURN_WAIT_LINK: return "wait_link";
    case AUTO_RETURN_TURN: return "turn";
    case AUTO_RETURN_FOLLOW: return "follow";
    case AUTO_RETURN_DONE: return "done";
    case AUTO_RETURN_ABORT: return "abort";
    default: return "unknown";
  }
}

bool autoReturnDriving() {
  return autoReturnState == AUTO_RETURN_TURN || autoReturnState == AUTO_RETURN_FOLLOW;
}

bool autoReturnGpsReady() {
  uint32_t gpsAge = gps.lastPvtMs ? (millis() - gps.lastPvtMs) : 999999UL;
  return gps.valid && gps.fix && gpsAge <= autoReturnGpsTimeoutMs;
}

int autoReturnPhysIndex(uint16_t logicalIdx) {
  if (logicalIdx >= autoReturnCount) return -1;
  uint16_t oldest = (autoReturnHead + AUTO_RETURN_MAX_POINTS - autoReturnCount) % AUTO_RETURN_MAX_POINTS;
  return (oldest + logicalIdx) % AUTO_RETURN_MAX_POINTS;
}

bool autoReturnGetPoint(uint16_t logicalIdx, AutoReturnPoint &out) {
  int p = autoReturnPhysIndex(logicalIdx);
  if (p < 0) return false;
  out = autoReturnPath[p];
  return true;
}

void autoReturnResetOutputs() {
  autoReturnCmdThrottle = 0.0f;
  autoReturnCmdBrake = 0.0f;
  autoReturnCmdSteer = 0.0f;
  autoReturnCmdGear = 1;
  autoReturnPulseOn = false;
}

void autoReturnSetState(AutoReturnState st, const String &txt) {
  if (autoReturnState != st) {
    autoReturnState = st;
    autoReturnStateSinceMs = millis();
    logf("AUTO_RETURN state=%s status=%s", autoReturnStateName().c_str(), txt.c_str());
  } else {
    autoReturnState = st;
  }
  autoReturnStatusText = txt;
}

void autoReturnAbort(const String &reason) {
  autoReturnAbortReason = reason;
  autoReturnResetOutputs();
  autoReturnSetState(AUTO_RETURN_ABORT, "abort: " + reason);
  logf("AUTO_RETURN ABORT: %s", reason.c_str());
}

void autoReturnStopDone(const String &reason) {
  autoReturnResetOutputs();
  autoReturnSetState(AUTO_RETURN_DONE, reason);
  logf("AUTO_RETURN DONE: %s", reason.c_str());
}

bool autoReturnReady() {
  if (!autoReturnGpsReady()) return false;
  if (!canCompassOk) return false;
  if (autoReturnCount < autoReturnMinPoints) return false;
  return true;
}

void autoReturnRecordBreadcrumb(bool controlPresent) {
  (void)controlPresent; // точки пишем всегда по GPS/скорости
  if (autoReturnDriving()) return;
  if (!autoReturnGpsReady()) return;
  if (gps.gSpeedMS < autoReturnMinRecordSpeedMps) return;

  if (autoReturnCount == 0) {
    autoReturnPath[autoReturnHead] = autoReturnMakePoint(gps.lat, gps.lon);
    autoReturnHead = (autoReturnHead + 1) % AUTO_RETURN_MAX_POINTS;
    autoReturnCount = 1;
    autoReturnLastRecordLat = gps.lat;
    autoReturnLastRecordLon = gps.lon;
    autoReturnLastRecordMs = millis();
    return;
  }

  float d = missionDistanceM(autoReturnLastRecordLat, autoReturnLastRecordLon, gps.lat, gps.lon);
  if (d < autoReturnBreadcrumbStepM) return;

  autoReturnPath[autoReturnHead] = autoReturnMakePoint(gps.lat, gps.lon);
  autoReturnHead = (autoReturnHead + 1) % AUTO_RETURN_MAX_POINTS;
  if (autoReturnCount < AUTO_RETURN_MAX_POINTS) autoReturnCount++;

  autoReturnLastRecordLat = gps.lat;
  autoReturnLastRecordLon = gps.lon;
  autoReturnLastRecordMs = millis();
}

bool autoReturnPrepareStart() {
  if (!autoReturnGpsReady()) { autoReturnStatusText = "not ready: GPS AGE/FIX"; return false; }
  if (!canCompassOk) { autoReturnStatusText = "not ready: NO COMPASS"; return false; }
  if (autoReturnCount < autoReturnMinPoints) { autoReturnStatusText = "not ready: few breadcrumbs"; return false; }

  autoReturnTargetLogical = (int16_t)autoReturnCount - 2;
  if (autoReturnTargetLogical < 0) { autoReturnStatusText = "not ready: target idx"; return false; }

  autoReturnStartedMs = millis();
  autoReturnLegStartLat = gps.lat;
  autoReturnLegStartLon = gps.lon;
  autoReturnTurnStartLat = gps.lat;
  autoReturnTurnStartLon = gps.lon;
  autoReturnAbortReason = "";
  missionStop("auto return override");
  autoReturnSetState(AUTO_RETURN_TURN, "turn to return path");
  return true;
}

void autoReturnUpdateTurn() {
  autoReturnResetOutputs();
  if (!autoReturnGpsReady()) { autoReturnAbort("GPS AGE/FIX"); return; }
  if (!canCompassOk) { autoReturnAbort("NO COMPASS"); return; }
  if (autoReturnTargetLogical < 0) { autoReturnStopDone("return done"); return; }

  AutoReturnPoint target;
  if (!autoReturnGetPoint((uint16_t)autoReturnTargetLogical, target)) { autoReturnAbort("bad target"); return; }

  float moved = missionDistanceM(autoReturnTurnStartLat, autoReturnTurnStartLon, gps.lat, gps.lon);
  if (moved > autoReturnTurnAbortM) { autoReturnAbort("turn moved too far"); return; }
  if ((uint32_t)(millis() - autoReturnStateSinceMs) > autoReturnTurnMaxMs) { autoReturnAbort("turn timeout"); return; }

  autoReturnDistanceToTargetM = missionDistanceM(gps.lat, gps.lon, autoReturnLat(target), autoReturnLon(target));
  autoReturnBearingToTargetDeg = missionBearingDeg(gps.lat, gps.lon, autoReturnLat(target), autoReturnLon(target));
  autoReturnHeadingErrorDeg = missionAngleErrorDeg(autoReturnBearingToTargetDeg, canCompassHeadingDeg);
  autoReturnCrossTrackM = 0.0f;

  if (fabsf(autoReturnHeadingErrorDeg) <= autoReturnTurnOkDeg) {
    autoReturnLegStartLat = gps.lat;
    autoReturnLegStartLon = gps.lon;
    autoReturnSetState(AUTO_RETURN_FOLLOW, "follow breadcrumbs");
    return;
  }

  float s = (autoReturnHeadingErrorDeg >= 0.0f) ? 1.0f : -1.0f;
  uint32_t phase = (millis() - autoReturnStateSinceMs) / autoReturnTurnPulseMs;
  bool forwardPulse = (phase % 2) == 0;
  autoReturnCmdSteer = s;
  autoReturnCmdGear = forwardPulse ? 1 : -1;
  autoReturnCmdThrottle = autoReturnRealDrive ? autoReturnTurnThrottle : 0.0f;
  autoReturnCmdBrake = 0.0f;
  autoReturnPulseOn = true;
  autoReturnStatusText = String("turn err=") + String(autoReturnHeadingErrorDeg, 1) + " moved=" + String(moved, 1);
}

void autoReturnUpdateFollow() {
  autoReturnResetOutputs();
  if (!autoReturnGpsReady()) { autoReturnAbort("GPS AGE/FIX"); return; }
  if (!canCompassOk) { autoReturnAbort("NO COMPASS"); return; }
  if (autoReturnTargetLogical < 0) { autoReturnStopDone("return done"); return; }

  AutoReturnPoint target;
  if (!autoReturnGetPoint((uint16_t)autoReturnTargetLogical, target)) { autoReturnAbort("bad target"); return; }

  autoReturnDistanceToTargetM = missionDistanceM(gps.lat, gps.lon, autoReturnLat(target), autoReturnLon(target));
  autoReturnBearingToTargetDeg = missionBearingDeg(gps.lat, gps.lon, autoReturnLat(target), autoReturnLon(target));

  if (autoReturnDistanceToTargetM <= autoReturnWpRadiusM) {
    autoReturnTargetLogical--;
    autoReturnLegStartLat = gps.lat;
    autoReturnLegStartLon = gps.lon;
    if (autoReturnTargetLogical < 0) { autoReturnStopDone("returned to first breadcrumb"); return; }
    autoReturnStatusText = String("breadcrumb reached, next=") + String(autoReturnTargetLogical);
    return;
  }

  float lineBearing = missionBearingDeg(autoReturnLegStartLat, autoReturnLegStartLon, autoReturnLat(target), autoReturnLon(target));
  autoReturnCrossTrackM = missionCrossTrackErrorM(autoReturnLegStartLat, autoReturnLegStartLon, autoReturnLat(target), autoReturnLon(target), gps.lat, gps.lon);
  float lineCorrectionDeg = constrain(-autoReturnCrossTrackM * autoReturnLineGainDegPerM, -45.0f, 45.0f);
  float desiredBearing = lineBearing + lineCorrectionDeg;
  while (desiredBearing < 0.0f) desiredBearing += 360.0f;
  while (desiredBearing >= 360.0f) desiredBearing -= 360.0f;

  autoReturnHeadingErrorDeg = missionAngleErrorDeg(desiredBearing, canCompassHeadingDeg);
  autoReturnCmdSteer = constrain(autoReturnHeadingErrorDeg / autoReturnSteerFullErrorDeg, -1.0f, 1.0f);
  autoReturnCmdGear = 1;
  autoReturnCmdBrake = 0.0f;

  float speedKmh = gps.gSpeedMS * 3.6f;
  uint32_t periodMs = (uint32_t)constrain(autoReturnPulsePeriodS * 1000.0f, 1000.0f, 10000.0f);
  uint32_t onMs = (uint32_t)((float)periodMs * constrain(autoReturnPulseDutyPct, 0.0f, 100.0f) / 100.0f);
  uint32_t phase = autoReturnStartedMs ? ((millis() - autoReturnStartedMs) % periodMs) : 0;
  autoReturnPulseOn = (phase < onMs);

  if (fabsf(autoReturnHeadingErrorDeg) > 90.0f) {
    autoReturnCmdThrottle = 0.0f;
    autoReturnPulseOn = false;
    autoReturnStatusText = "align, no throttle";
    return;
  }

  if (speedKmh >= autoReturnTargetSpeedKmh) {
    autoReturnCmdThrottle = 0.0f;
    autoReturnPulseOn = false;
    autoReturnStatusText = "speed limit";
  } else {
    autoReturnCmdThrottle = (autoReturnRealDrive && autoReturnPulseOn) ? autoReturnFollowThrottle : 0.0f;
    autoReturnStatusText = autoReturnPulseOn ? "return pulse" : "return pause";
  }
}

void autoReturnUpdate(bool crsfOk, bool webOk) {
  if (!autoReturnEnabled) {
    if (autoReturnState == AUTO_RETURN_WAIT_LINK ||
        autoReturnState == AUTO_RETURN_TURN ||
        autoReturnState == AUTO_RETURN_FOLLOW) {
      autoReturnResetOutputs();
      autoReturnSetState(AUTO_RETURN_IDLE, "disabled");
      autoReturnAbortReason = "disabled";
    }
    autoReturnLostSinceMs = 0;
    return;
  }
  bool allLinksLost = !crsfOk && !webOk;
  bool active = autoReturnDriving();
  if (!allLinksLost && autoReturnState == AUTO_RETURN_WAIT_LINK) {
    autoReturnLostSinceMs = 0;
    autoReturnResetOutputs();
    autoReturnSetState(AUTO_RETURN_IDLE, "link restored");
    return;
  }
  if (!allLinksLost && active) { autoReturnAbort("link restored"); return; }
  if (allLinksLost) {
    if (autoReturnLostSinceMs == 0) {
      autoReturnLostSinceMs = millis();
      if (autoReturnState == AUTO_RETURN_IDLE || autoReturnState == AUTO_RETURN_DONE || autoReturnState == AUTO_RETURN_ABORT) {
        autoReturnSetState(AUTO_RETURN_WAIT_LINK, "all links lost, waiting");
      }
    }
  } else if (!active) {
    autoReturnLostSinceMs = 0;
  }
  if (autoReturnState == AUTO_RETURN_WAIT_LINK) {
    autoReturnResetOutputs();
    uint32_t waited = autoReturnLostSinceMs ? (millis() - autoReturnLostSinceMs) : 0;
    if (waited < autoReturnWaitMs) {
      autoReturnStatusText = String("waiting ") + String((autoReturnWaitMs - waited) / 1000UL) + "s";
      return;
    }
    autoReturnPrepareStart();
    return;
  }
  if (autoReturnState == AUTO_RETURN_TURN) { autoReturnUpdateTurn(); return; }
  if (autoReturnState == AUTO_RETURN_FOLLOW) { autoReturnUpdateFollow(); return; }
}

String autoReturnPathJson() {
  String j;
  j.reserve(4096);
  j += "{\"count\":" + String(autoReturnCount) + ",\"points\":[";
  uint16_t maxOut = 1200;
  uint16_t step = 1;
  if (autoReturnCount > maxOut) step = (autoReturnCount + maxOut - 1) / maxOut;
  bool first = true;
  for (uint16_t i = 0; i < autoReturnCount; i += step) {
    AutoReturnPoint p;
    if (!autoReturnGetPoint(i, p)) continue;
    if (!first) j += ",";
    first = false;
    j += "[" + String(autoReturnLat(p), 7) + "," + String(autoReturnLon(p), 7) + "]";
  }
  j += "]}";
  return j;
}




String autoReturnConfigJson() {
  normalizeAutoReturnSettings();
  String j;
  j.reserve(620);
  j += "{";
  j += "\"ok\":true,";
  j += "\"wait_s\":" + jsonNum((double)autoReturnWaitMs / 1000.0, 1) + ",";
  j += "\"gps_timeout_s\":" + jsonNum((double)autoReturnGpsTimeoutMs / 1000.0, 1) + ",";
  j += "\"breadcrumb_step_m\":" + jsonNum(autoReturnBreadcrumbStepM, 2) + ",";
  j += "\"min_record_speed_mps\":" + jsonNum(autoReturnMinRecordSpeedMps, 2) + ",";
  j += "\"min_points\":" + String(autoReturnMinPoints) + ",";
  j += "\"wp_radius_m\":" + jsonNum(autoReturnWpRadiusM, 2) + ",";
  j += "\"turn_ok_deg\":" + jsonNum(autoReturnTurnOkDeg, 1) + ",";
  j += "\"turn_abort_m\":" + jsonNum(autoReturnTurnAbortM, 1) + ",";
  j += "\"turn_max_s\":" + jsonNum((double)autoReturnTurnMaxMs / 1000.0, 1) + ",";
  j += "\"turn_pulse_s\":" + jsonNum((double)autoReturnTurnPulseMs / 1000.0, 2) + ",";
  j += "\"turn_throttle\":" + jsonNum(autoReturnTurnThrottle, 3) + ",";
  j += "\"follow_throttle\":" + jsonNum(autoReturnFollowThrottle, 3) + ",";
  j += "\"target_speed_kmh\":" + jsonNum(autoReturnTargetSpeedKmh, 1) + ",";
  j += "\"pulse_period_s\":" + jsonNum(autoReturnPulsePeriodS, 1) + ",";
  j += "\"pulse_duty_pct\":" + jsonNum(autoReturnPulseDutyPct, 1) + ",";
  j += "\"steer_full_error_deg\":" + jsonNum(autoReturnSteerFullErrorDeg, 1) + ",";
  j += "\"line_gain_deg_per_m\":" + jsonNum(autoReturnLineGainDegPerM, 2) + ",";
  j += "\"real_drive\":" + String(autoReturnRealDrive ? "true" : "false");
  j += "}";
  return j;
}

void handleAutoReturnConfig() {
  if (server.hasArg("wait_s")) autoReturnWaitMs = (uint32_t)(server.arg("wait_s").toFloat() * 1000.0f);
  if (server.hasArg("gps_s")) autoReturnGpsTimeoutMs = (uint32_t)(server.arg("gps_s").toFloat() * 1000.0f);
  if (server.hasArg("step_m")) autoReturnBreadcrumbStepM = server.arg("step_m").toFloat();
  if (server.hasArg("min_speed_mps")) autoReturnMinRecordSpeedMps = server.arg("min_speed_mps").toFloat();
  if (server.hasArg("min_pts")) autoReturnMinPoints = (uint8_t)server.arg("min_pts").toInt();
  if (server.hasArg("wp_radius_m")) autoReturnWpRadiusM = server.arg("wp_radius_m").toFloat();
  if (server.hasArg("turn_ok_deg")) autoReturnTurnOkDeg = server.arg("turn_ok_deg").toFloat();
  if (server.hasArg("turn_abort_m")) autoReturnTurnAbortM = server.arg("turn_abort_m").toFloat();
  if (server.hasArg("turn_max_s")) autoReturnTurnMaxMs = (uint32_t)(server.arg("turn_max_s").toFloat() * 1000.0f);
  if (server.hasArg("turn_pulse_s")) autoReturnTurnPulseMs = (uint32_t)(server.arg("turn_pulse_s").toFloat() * 1000.0f);
  if (server.hasArg("turn_thr")) autoReturnTurnThrottle = server.arg("turn_thr").toFloat();
  if (server.hasArg("follow_thr")) autoReturnFollowThrottle = server.arg("follow_thr").toFloat();
  if (server.hasArg("target_speed")) autoReturnTargetSpeedKmh = server.arg("target_speed").toFloat();
  if (server.hasArg("pulse_period")) autoReturnPulsePeriodS = server.arg("pulse_period").toFloat();
  if (server.hasArg("pulse_duty")) autoReturnPulseDutyPct = server.arg("pulse_duty").toFloat();
  if (server.hasArg("steer_full")) autoReturnSteerFullErrorDeg = server.arg("steer_full").toFloat();
  if (server.hasArg("line_gain")) autoReturnLineGainDegPerM = server.arg("line_gain").toFloat();
  if (server.hasArg("real_drive")) autoReturnRealDrive = server.arg("real_drive").toInt() != 0;

  if (server.args() > 0) {
    saveAutoReturnSettings();
    appendLogLine("AUTO_RETURN config saved");
  } else {
    normalizeAutoReturnSettings();
  }

  sendNoStoreJson(200, autoReturnConfigJson());
}

void handleAutoReturnStatus() {
  uint32_t waitLeftMs = 0;
  if (autoReturnState == AUTO_RETURN_WAIT_LINK) {
    uint32_t waited = millis() - autoReturnStateSinceMs;
    waitLeftMs = waited >= autoReturnWaitMs ? 0 : (autoReturnWaitMs - waited);
  }

  String j;
  j.reserve(720);
  j += "{";
  j += "\"ok\":true,";
  j += "\"enabled\":" + String(autoReturnEnabled ? "true" : "false") + ",";
  j += "\"state\":\"" + String(autoReturnStateName()) + "\",";
  j += "\"ready\":" + String(autoReturnReady() ? "true" : "false") + ",";
  j += "\"points\":" + String(autoReturnCount) + ",";
  j += "\"wait_left_ms\":" + String(waitLeftMs) + ",";
  j += "\"gps_ready\":" + String(autoReturnGpsReady() ? "true" : "false") + ",";
  j += "\"compass_ok\":" + String(canCompassOk ? "true" : "false") + ",";
  j += "\"target_idx\":" + String(autoReturnTargetLogical) + ",";
  j += "\"dist_m\":" + jsonNum(autoReturnDistanceToTargetM, 1) + ",";
  j += "\"heading_error\":" + jsonNum(autoReturnHeadingErrorDeg, 1) + ",";
  j += "\"cfg_target_speed\":" + jsonNum(autoReturnTargetSpeedKmh, 1) + ",";
  j += "\"cfg_follow_thr\":" + jsonNum(autoReturnFollowThrottle, 3) + ",";
  j += "\"cfg_pulse_period\":" + jsonNum(autoReturnPulsePeriodS, 1) + ",";
  j += "\"cfg_pulse_duty\":" + jsonNum(autoReturnPulseDutyPct, 1) + ",";
  j += "\"status\":\"" + jsonEscape(autoReturnStatusText) + "\"";
  j += "}";
  sendNoStoreJson(200, j);
}

void handleAutoReturnSet() {
  bool en = autoReturnEnabled;
  if (server.hasArg("en")) {
    en = server.arg("en").toInt() != 0;
  } else if (server.hasArg("enable")) {
    en = server.arg("enable").toInt() != 0;
  }

  autoReturnEnabled = en;

  // autoReturnEnabled is deliberately RAM-only: after reboot RETURN is OFF.

  if (!autoReturnEnabled) {
    if (autoReturnState == AUTO_RETURN_WAIT_LINK ||
        autoReturnState == AUTO_RETURN_TURN ||
        autoReturnState == AUTO_RETURN_FOLLOW) {
      autoReturnResetOutputs();
      autoReturnSetState(AUTO_RETURN_IDLE, "disabled");
      autoReturnAbortReason = "disabled";
    }
  }

  if (server.hasArg("back")) {
    String back = server.arg("back");
    if (back.length() == 0) back = "/";
    if (back[0] != '/') back = "/";
    server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    server.sendHeader("Pragma", "no-cache");
    server.sendHeader("Expires", "0");
    server.sendHeader("Location", back);
    server.send(303, "text/plain", "");
    return;
  }

  sendNoStoreJson(200, String("{\"ok\":true,\"auto_return_enabled\":") +
                  (autoReturnEnabled ? "true" : "false") + "}");
}

void handleReturnPathJson() {
  server.send(200, "application/json; charset=utf-8", autoReturnPathJson());
}


String videoOverlayPage() {
  String h;
  h.reserve(24000);

  h += "<!DOCTYPE html><html><head><meta charset='utf-8'>";
  h += "<meta name='viewport' content='width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no'>";
  h += "<title>QuadRC Video</title>";
  h += "<style>";
  h += ":root{--vhud-scale:";
  h += String(VIDEO_FULLSCREEN_HUD_SCALE, 2);
  h += ";--ch-size:";
  h += String(VIDEO_CROSSHAIR_SIZE);
  h += "px;--ch-gap:";
  h += String(VIDEO_CROSSHAIR_GAP);
  h += "px;--ch-thick:";
  h += String(VIDEO_CROSSHAIR_THICK);
  h += "px;--ch-dot:";
  h += String(VIDEO_CROSSHAIR_DOT);
  h += "px;--ch-off-x:";
  h += String(VIDEO_CROSSHAIR_OFFSET_X);
  h += "px;--ch-off-y:";
  h += String(VIDEO_CROSSHAIR_OFFSET_Y);
  h += "px;--ch-color:";
  h += VIDEO_CROSSHAIR_COLOR;
  h += ";}";
  h += "html,body{margin:0;width:100%;height:100%;overflow:hidden;background:#000;color:#eee;font-family:Arial,sans-serif;}";
  h += ".camview{position:fixed;inset:0;display:block;width:100vw;height:100vh;max-width:none;background:#111;border:0;border-radius:0;overflow:hidden}";
  h += ".camimg,.camframe{position:absolute;inset:0;width:100%;height:100%;background:#111;border:0;border-radius:0;overflow:hidden;z-index:1}.mainCrosshair{position:absolute;z-index:24;left:50%;top:50%;width:100px;height:100px;transform:translate(-50%,-50%);color:#99ff99;filter:drop-shadow(0 0 7px rgba(0,0,0,.75));pointer-events:none}.mainCrosshair .ch{position:absolute;background:currentColor;border-radius:999px;box-shadow:0 0 10px currentColor}.mainCrosshair .dot{left:50%;top:50%;width:3px;height:3px;transform:translate(-50%,-50%)}.mainCrosshair .h{height:3px;top:50%;transform:translateY(-50%)}.mainCrosshair .v{width:3px;left:50%;transform:translateX(-50%)}.mainCrosshair .left{left:0;right:calc(50% + 30px)}.mainCrosshair .right{right:0;left:calc(50% + 30px)}.mainCrosshair .top{top:0;bottom:calc(50% + 30px)}.mainCrosshair .bottom{bottom:0;top:calc(50% + 30px)}";
  h += ".ok{color:#9f9}.bad{color:#f66}.warn{color:#ffd36b}.mono{font-family:Consolas,monospace}";
  h += ".batOverlay{position:absolute;z-index:20;top:calc(10px * var(--vhud-scale));right:calc(12px * var(--vhud-scale));padding:0;font-size:calc(18px * var(--vhud-scale));font-weight:bold;background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}.fuelOverlay{position:absolute;z-index:23;right:calc(12px * var(--vhud-scale));bottom:calc(12px * var(--vhud-scale));width:20%;min-width:calc(118px * var(--vhud-scale));max-width:calc(180px * var(--vhud-scale));height:calc(22px * var(--vhud-scale));font-size:calc(12px * var(--vhud-scale));font-weight:bold;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}.fuelText{position:absolute;left:0;right:0;top:0;text-align:center;line-height:1}.fuelBar{position:absolute;left:0;right:0;bottom:0;height:calc(10px * var(--vhud-scale));border:calc(1px * var(--vhud-scale)) solid currentColor;border-radius:calc(3px * var(--vhud-scale));background:rgba(0,0,0,.45);overflow:hidden}.fuelFill{height:100%;width:0%;background:currentColor;opacity:.88;border-radius:2px}";
  h += ".linkOverlay{position:absolute;z-index:20;top:calc(8px * var(--vhud-scale));left:calc(10px * var(--vhud-scale));padding:0;font-size:calc(14px * var(--vhud-scale));font-weight:bold;line-height:1.12;background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}";
  h += ".compassOverlay{position:absolute;z-index:21;left:0;right:0;top:calc(8px * var(--vhud-scale));margin:auto;width:min(82%,calc(560px * var(--vhud-scale)));text-align:center;font-size:calc(16px * var(--vhud-scale));font-weight:bold;background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}";
  h += ".compassHdg{font-size:calc(18px * var(--vhud-scale));line-height:1.0;margin-bottom:calc(6px * var(--vhud-scale))}";
  h += ".compassTapeBox{position:relative;height:calc(20px * var(--vhud-scale));overflow:hidden}";
  h += ".compassCenter{position:absolute;left:50%;top:calc(2px * var(--vhud-scale));bottom:calc(2px * var(--vhud-scale));width:calc(2px * var(--vhud-scale));background:currentColor;opacity:.8}";
  h += ".linkOverlay,.batOverlay,.fuelOverlay,.rollOverlay,.pitchOverlay,.compassOverlay,.crosshair{pointer-events:none}";
  h += ".compassTape{position:relative;height:calc(20px * var(--vhud-scale));font-size:calc(12px * var(--vhud-scale));font-weight:bold;opacity:.9;white-space:nowrap}";
  h += ".compassMark{position:absolute;top:0;transform:translateX(-50%)}";
  h += ".compassTick{position:absolute;bottom:0;width:calc(1px * var(--vhud-scale));height:calc(4px * var(--vhud-scale));background:currentColor;opacity:.65;transform:translateX(-50%)}";
  h += ".compassTick.major{height:calc(7px * var(--vhud-scale));width:calc(2px * var(--vhud-scale));opacity:.85}";
  h += ".pitchOverlay{position:absolute;z-index:23;right:calc(8px * var(--vhud-scale));top:50%;transform:translateY(-50%);width:calc(30px * var(--vhud-scale));height:calc(190px * var(--vhud-scale));background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85);overflow:hidden}";
  h += ".pitchTape{position:relative;width:100%;height:100%;font-size:calc(12px * var(--vhud-scale));font-weight:bold}";
  h += ".pitchMark{position:absolute;right:calc(15px * var(--vhud-scale));transform:translateY(-50%);white-space:nowrap}";
  h += ".pitchTick{position:absolute;right:0;width:calc(9px * var(--vhud-scale));height:calc(1px * var(--vhud-scale));background:currentColor;opacity:.65}";
  h += ".pitchTick.major{width:calc(15px * var(--vhud-scale));height:calc(2px * var(--vhud-scale));opacity:.85}";
  h += ".pitchCenter{position:absolute;right:0;top:50%;width:calc(22px * var(--vhud-scale));height:calc(2px * var(--vhud-scale));background:#e22}";
  h += ".rollOverlay{position:absolute;z-index:22;left:50%;bottom:calc(23px * var(--vhud-scale));width:calc(520px * var(--vhud-scale));height:calc(58px * var(--vhud-scale));transform:translateX(-50%);background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85);overflow:hidden}";
  h += ".rollSvg{width:100%;height:100%;overflow:visible}";
  h += ".rollText{font-size:calc(14px * var(--vhud-scale));font-weight:bold;fill:currentColor}";
  h += ".rollLine{stroke:currentColor;stroke-width:calc(1.5px * var(--vhud-scale));opacity:.9}";
  h += ".rollLine.minor{stroke-width:calc(1px * var(--vhud-scale));opacity:.65}";
  h += ".rollPointer{fill:#d22;stroke:#d22}";
  h += ".crosshair{position:absolute;z-index:24;left:calc(50% + var(--ch-off-x));top:calc(50% + var(--ch-off-y));width:var(--ch-size);height:var(--ch-size);transform:translate(-50%,-50%);color:var(--ch-color);filter:drop-shadow(0 0 7px rgba(0,0,0,.75))}";
  h += ".crosshair .ch{position:absolute;background:currentColor;border-radius:999px;box-shadow:0 0 10px currentColor}";
  h += ".crosshair .dot{left:50%;top:50%;width:var(--ch-dot);height:var(--ch-dot);transform:translate(-50%,-50%)}";
  h += ".crosshair .h{height:var(--ch-thick);top:50%;transform:translateY(-50%)}";
  h += ".crosshair .v{width:var(--ch-thick);left:50%;transform:translateX(-50%)}";
  h += ".crosshair .left{left:0;right:calc(50% + var(--ch-gap))}";
  h += ".crosshair .right{right:0;left:calc(50% + var(--ch-gap))}";
  h += ".crosshair .top{top:0;bottom:calc(50% + var(--ch-gap))}";
  h += ".crosshair .bottom{bottom:0;top:calc(50% + var(--ch-gap))}";
  h += "</style></head><body>";

  h += "<div class='camview'>";
  h += "<div id='linkOverlay' class='linkOverlay ok'>GPS --<br>RSSI1 --<br>RSSI2 --<br>LQ --<br>SNR --</div>";
  h += "<div id='batOverlay' class='batOverlay ok'>--.-- V&nbsp;&nbsp;--%</div><div id='fuelOverlay' class='fuelOverlay bad'><div id='fuelText' class='fuelText'>FUEL 0%</div><div class='fuelBar'><div id='fuelFill' class='fuelFill'></div></div></div>";
  h += "<div id='rollOverlay' class='rollOverlay bad'><svg id='rollSvg' class='rollSvg' viewBox='0 0 520 58'></svg></div>";
  h += "<div id='pitchOverlay' class='pitchOverlay bad'><div id='pitchTape' class='pitchTape'></div><div class='pitchCenter'></div></div>";
  h += "<div id='compassOverlay' class='compassOverlay ok'><div id='compassHdg' class='compassHdg'>HDG ---°</div><div class='compassTapeBox'><div id='compassTape' class='compassTape'></div><div class='compassCenter'></div></div></div>";
  h += "<div id='crosshair' class='crosshair'><div class='ch h left'></div><div class='ch h right'></div><div class='ch v top'></div><div class='ch v bottom'></div><div class='ch dot'></div></div>";
  h += "<iframe id='camFrame' class='camframe' style='display:block;overflow:hidden' scrolling='no' allow='autoplay; fullscreen' referrerpolicy='no-referrer' src='http://";
  h += GO2RTC_HOST;
  h += ":";
  h += String(GO2RTC_PORT);
  h += "/webrtc.html?src=";
  h += GO2RTC_STREAM;
  h += "&media=video+audio'></iframe>";
  h += "</div>";

  h += "<script>";
  h += "function fmtOdoMeters(km){let m=Math.max(0,Math.round((Number(km)||0)*1000));return String(m).replace(/\\B(?=(\\d{3})+(?!\\d))/g,' ');}";
  h += "const compassDirs=['N','NE','E','SE','S','SW','W','NW'];function angDiff(a,b){let d=((a-b+540)%360)-180;return d;}function updateCompassTape(hdg,ok){let tape=document.getElementById('compassTape');if(!tape)return;if(!ok){tape.innerHTML='<span class=\\'compassMark\\' style=\\'left:50%\\'>---</span>';return;}let w=tape.parentElement?tape.parentElement.clientWidth:400;let pxPerDeg=w/90;let html='';for(let a=-360;a<=720;a+=5){let d=angDiff(a,hdg);if(Math.abs(d)<=100){let left=50+(d*pxPerDeg*100/w);let major=((Math.round(a)%45+45)%45)==0;html+='<span class=\\'compassTick '+(major?'major':'')+'\\' style=\\'left:'+left.toFixed(2)+'%\\'></span>';}}for(let cycle=-1;cycle<=1;cycle++){for(let i=0;i<8;i++){let a=i*45+cycle*360;let d=angDiff(a,hdg);if(Math.abs(d)<=100){let left=50+(d*pxPerDeg*100/w);html+='<span class=\\'compassMark\\' style=\\'left:'+left.toFixed(2)+'%\\'>'+compassDirs[i]+'</span>';}}}tape.innerHTML=html;}function updatePitchTape(pitch,ok){let box=document.getElementById('pitchOverlay');let tape=document.getElementById('pitchTape');if(!box||!tape)return;box.className='pitchOverlay '+(ok?'ok':'bad');if(!ok){tape.innerHTML='';return;}let h=tape.clientHeight||210;let pxPerDeg=h/40;let html='';for(let a=-90;a<=90;a+=5){let d=a-pitch;if(Math.abs(d)<=30){let top=50-(d*pxPerDeg*100/h);let major=(Math.round(a)%10)==0;html+='<span class=\\'pitchTick '+(major?'major':'')+'\\' style=\\'top:'+top.toFixed(2)+'%\\'></span>';if(major){html+='<span class=\\'pitchMark\\' style=\\'top:'+top.toFixed(2)+'%\\'>'+a+'</span>';}}}tape.innerHTML=html;}function updateRollOverlay(roll,ok){let ro=document.getElementById('rollOverlay');let svg=document.getElementById('rollSvg');if(!ro||!svg)return;ro.className='rollOverlay '+(ok?'ok':'bad');if(!ok){svg.innerHTML='';return;}let cx=260,cy=275,r=255;let html='<path d=\\'M '+(cx-r)+' '+cy+' A '+r+' '+r+' 0 0 1 '+(cx+r)+' '+cy+'\\' class=\\'rollLine minor\\' fill=\\'none\\'/>';for(let a=-60;a<=60;a+=5){let d=a-roll;if(Math.abs(d)<=70){let rad=d*Math.PI/180;let x1=cx+r*Math.sin(rad);let y1=cy-r*Math.cos(rad);let len=(a%10==0)?11:6;let x2=cx+(r-len)*Math.sin(rad);let y2=cy-(r-len)*Math.cos(rad);let cls=(a%10==0)?'rollLine':'rollLine minor';html+='<line x1=\\''+x1.toFixed(1)+'\\' y1=\\''+y1.toFixed(1)+'\\' x2=\\''+x2.toFixed(1)+'\\' y2=\\''+y2.toFixed(1)+'\\' class=\\''+cls+'\\'/>';if(a%10==0){let xt=cx+(r-24)*Math.sin(rad);let yt=cy-(r-24)*Math.cos(rad)+4;html+='<text x=\\''+xt.toFixed(1)+'\\' y=\\''+yt.toFixed(1)+'\\' text-anchor=\\'middle\\' class=\\'rollText\\'>'+Math.abs(a)+'</text>';}}}html+='<polygon points=\\''+cx+',18 '+(cx-7)+',30 '+(cx+7)+',30\\' class=\\'rollPointer\\'/>';svg.innerHTML=html;}";
  h += "function xB2Icon(){return `<svg viewBox='0 8.8 32 14.2' aria-hidden='true' style='display:inline-block;width:1.65em;height:0.74em;vertical-align:-0.02em;margin:0 0.18em 0 0.04em'><path d='M31.937 9.287c-0.011 0-0.016-0.005-0.020-0.005-0.011 0-0.021 0.005-0.032 0.011-20.172 2.031-29.651 10.801-31.885 12.959l0.297 0.468h3.525c9.161-9.213 21.541-12.271 28.089-13.276l0.005 0.005c0.004 0 0.009-0.011 0.015-0.011 0.037-0.005 0.068-0.036 0.068-0.077 0-0.037-0.027-0.063-0.063-0.073zM0.505 14.011l-0.213 0.401 4.328 3.156c0.875-0.511 1.771-0.984 2.683-1.432l-2.901-2.125zM10.125 18.197c-0.719 0.532-1.448 1.095-2.235 1.756l3.803 2.765h3.943l0.167-0.359z' fill='currentColor'/></svg>`;}function batteryOverlayHtml(j){let b1=`<span class='${j.battery_low?'bad':'ok'}'>B1 ${j.battery_v.toFixed(2)} V ${j.battery_percent.toFixed(0)}%</span>`;let b2=`<span class='${j.battery2_low?'bad':'ok'}'>${xB2Icon()}B2: ${j.battery2_v.toFixed(2)} V ${j.battery2_percent.toFixed(0)}%</span>`;return b1+`<span style='opacity:.78;margin:0 .18em'> | </span>`+b2;}function updateFuelOverlay(j){let fo=document.getElementById('fuelOverlay'),ff=document.getElementById('fuelFill'),ft=document.getElementById('fuelText');if(!fo||!ff||!ft)return;let diag=String(j.fuel_diag||'ADS_OFF');let sensorOk=!!j.fuel_sensor_ok;let pct=sensorOk?Math.max(0,Math.min(100,Number(j.fuel_percent)||0)):0;ff.style.width=pct.toFixed(0)+'%';let label='FUEL ';if(diag==='ADS_OFF')label='збій датчика ';else if(diag==='SENSOR_OPEN')label='обрив датчика ';else if(diag==='SENSOR_SHORT')label='КЗ на корпус ';ft.textContent=label+pct.toFixed(0)+'%';fo.className='fuelOverlay '+(!sensorOk||pct<15?'bad':(pct<30?'warn':'ok'));}";
  h += "async function upd(){try{let r=await fetch('/status',{cache:'no-store'});if(!r.ok)throw new Error('status HTTP '+r.status);let j=await r.json();let bo=document.getElementById('batOverlay');let lo=document.getElementById('linkOverlay');if(bo){bo.innerHTML=batteryOverlayHtml(j);bo.className='batOverlay';}updateFuelOverlay(j);if(lo){if(j.link_stats_fresh){let gpsTxt=(j.gps_fix?'GPS FIX':'GPS NO FIX');lo.innerHTML=gpsTxt+'<br>RSSI1 -'+j.uplink_rssi_1+' dBm<br>RSSI2 -'+j.uplink_rssi_2+' dBm<br><span '+(j.uplink_lq<50?'class=bad':'')+'>LQ '+j.uplink_lq+'%</span><br>SNR '+j.uplink_snr+' dB';lo.className='linkOverlay '+((j.link_stats_fresh&&(Number(j.uplink_lq)||0)>=50)?'ok':'bad');}else{let gpsTxt=(j.gps_fix?'GPS FIX':'GPS NO FIX');lo.innerHTML=gpsTxt+'<br>RSSI1 --<br>RSSI2 --<br>LQ --<br>SNR --';lo.className='linkOverlay '+((j.link_stats_fresh&&(Number(j.uplink_lq)||0)>=50)?'ok':'bad');}}let co=document.getElementById('compassOverlay');let ch=document.getElementById('compassHdg');if(co&&ch){if(j.compass_seen){ch.textContent='HDG '+j.compass_heading.toFixed(0)+'°';co.className='compassOverlay '+(j.compass_ok?'ok':'bad');updateCompassTape(j.compass_heading,true);}else{ch.textContent='HDG ---°';co.className='compassOverlay bad';updateCompassTape(0,false);}}updatePitchTape(j.pitch_deg,j.attitude_ok);updateRollOverlay(j.roll_deg,j.attitude_ok);}catch(e){}}";
  h += "setInterval(upd,300);upd();";
  h += "</script></body></html>";
  return h;
}
void handleVideoOverlayPage() {
  server.send(200, "text/html; charset=utf-8", videoOverlayPage());
}

void handleMapPage() {
  String h;
  h.reserve(9000);

  h += "<!doctype html><html><head><meta charset='utf-8'>";
  h += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  h += "<title>QuadRC GPS Map</title>";
  h += "<link rel='stylesheet' href='https://unpkg.com/leaflet@1.9.4/dist/leaflet.css'>";
  h += "<style>";
  h += "html,body,#map{height:100%;margin:0;background:#111;color:#eee;font-family:Arial,sans-serif}";
  h += ".panel{position:absolute;z-index:999;left:10px;top:10px;background:rgba(0,0,0,.72);padding:8px 10px;border-radius:8px;font-size:14px;line-height:1.35}";
  h += ".ok{color:#6f6}.bad{color:#f66}.warn{color:#fc6}";
  h += ".btn{display:inline-block;margin-top:6px;padding:5px 8px;background:#286;border:1px solid #7fa;border-radius:5px;color:#fff;cursor:pointer}";
  h += "</style></head><body>";
  h += "<div id='map'></div>";
  h += "<div class='panel'>";
  h += "<b>QuadRC GPS</b><br>";
  h += "Статус: <span id='st' class='bad'>--</span><br>";
  h += "Fix: <span id='fix'>--</span>, SV: <span id='sv'>--</span><br>";
  h += "Lat/Lon: <span id='ll'>--</span><br>";
  h += "Швидкість: <span id='spd'>--</span><br>";
  h += "Курс: <span id='hdg'>--</span><br>";
  h += "Age: <span id='age'>--</span><br>";
  h += "<button class='btn' onclick='centerOnGps=true'>Центрувати</button> ";
  h += "<button class='btn' onclick='centerOnGps=false'>Не центрувати</button>";
  h += "</div>";
  h += "<script src='https://unpkg.com/leaflet@1.9.4/dist/leaflet.js'></script>";
  h += "</div>";

  h += "<script>";
  h += "let map=L.map('map',{zoomControl:true}).setView([48.45,35.05],18);";
  h += "let esri=L.tileLayer('https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/{z}/{y}/{x}',{maxZoom:20,attribution:'Esri'}).addTo(map);";
  h += "let labels=L.tileLayer('https://services.arcgisonline.com/ArcGIS/rest/services/Reference/World_Boundaries_and_Places/MapServer/tile/{z}/{y}/{x}',{maxZoom:20,attribution:'Esri labels'}).addTo(map);";
  h += "let roads=L.tileLayer('https://services.arcgisonline.com/ArcGIS/rest/services/Reference/World_Transportation/MapServer/tile/{z}/{y}/{x}',{maxZoom:20,attribution:'Esri roads'}).addTo(map);";
  h += "let marker=L.marker([48.45,35.05]).addTo(map);";
  h += "let track=L.polyline([], {weight:3}).addTo(map);";
  h += "let centerOnGps=true;";
  h += "function setTxt(id,t,cls){let e=document.getElementById(id);e.textContent=t;if(cls!==undefined)e.className=cls;}";
  h += "async function upd(){try{let r=await fetch('/gps.json',{cache:'no-store'});let g=await r.json();";
  h += "let ok=g.valid&&g.fresh&&g.fix;setTxt('st',ok?'GPS OK':(g.valid?'NO FIX':'NO DATA'),ok?'ok':'bad');";
  h += "setTxt('fix',g.fixType);setTxt('sv',g.numSV);setTxt('ll',g.lat.toFixed(7)+', '+g.lon.toFixed(7));";
  h += "setTxt('spd',g.speed_kmh.toFixed(2)+' km/h');setTxt('hdg',g.heading_deg.toFixed(1)+'°');setTxt('age',g.age_ms+' ms',g.fresh?'ok':'warn');";
  h += "if(g.valid&&Math.abs(g.lat)>0.0001&&Math.abs(g.lon)>0.0001){let p=[g.lat,g.lon];marker.setLatLng(p);track.addLatLng(p);if(centerOnGps)map.setView(p, Math.max(map.getZoom(),18));}";
  h += "}catch(e){setTxt('st','ERROR','bad');}}";
  h += "setInterval(upd,500);upd();";
  h += "</script></body></html>";

  server.send(200, "text/html; charset=utf-8", h);
}






// ===================== MISSION EXECUTOR HELPERS =====================

float missionDegToRad(float d) { return d * PI / 180.0f; }
float missionRadToDeg(float r) { return r * 180.0f / PI; }

float missionAngleErrorDeg(float target, float current) {
  float e = target - current;
  while (e > 180.0f) e -= 360.0f;
  while (e < -180.0f) e += 360.0f;
  return e;
}

float missionDistanceM(double lat1, double lon1, double lat2, double lon2) {
  const float R = 6371000.0f;
  float p1 = missionDegToRad((float)lat1);
  float p2 = missionDegToRad((float)lat2);
  float dp = missionDegToRad((float)(lat2 - lat1));
  float dl = missionDegToRad((float)(lon2 - lon1));
  float a = sinf(dp * 0.5f) * sinf(dp * 0.5f) +
            cosf(p1) * cosf(p2) * sinf(dl * 0.5f) * sinf(dl * 0.5f);
  float c = 2.0f * atan2f(sqrtf(a), sqrtf(1.0f - a));
  return R * c;
}

float missionBearingDeg(double lat1, double lon1, double lat2, double lon2) {
  float p1 = missionDegToRad((float)lat1);
  float p2 = missionDegToRad((float)lat2);
  float dl = missionDegToRad((float)(lon2 - lon1));
  float y = sinf(dl) * cosf(p2);
  float x = cosf(p1) * sinf(p2) - sinf(p1) * cosf(p2) * cosf(dl);
  float b = missionRadToDeg(atan2f(y, x));
  while (b < 0.0f) b += 360.0f;
  while (b >= 360.0f) b -= 360.0f;
  return b;
}


float missionCrossTrackErrorM(double lat1, double lon1, double lat2, double lon2, double lat, double lon) {
  float d13 = missionDistanceM(lat1, lon1, lat, lon) / 6371000.0f;
  float brg13 = missionDegToRad(missionBearingDeg(lat1, lon1, lat, lon));
  float brg12 = missionDegToRad(missionBearingDeg(lat1, lon1, lat2, lon2));
  return asinf(sinf(d13) * sinf(brg13 - brg12)) * 6371000.0f;
}

void missionApplyPause(bool pause, const String &reason) {
  missionAutoPaused = pause;
  missionPaused = missionUserPaused || missionAutoPaused;

  if (pause) {
    missionCmdThrottle = 0.0f;
    missionCmdBrake = 0.0f;
    missionCmdSteer = 0.0f;
    missionPulseOn = false;
    missionPauseReason = reason;
    missionStatusText = "paused: " + reason;
  } else if (missionUserPaused) {
    missionCmdThrottle = 0.0f;
    missionCmdBrake = 0.0f;
    missionCmdSteer = 0.0f;
    missionPulseOn = false;
    missionPauseReason = "user";
    missionStatusText = "paused: user";
  } else {
    missionPauseReason = "";
    missionPaused = false;
  }
}

bool missionFindNumber(const String &txt, const char *key, int from, float &out, int &nextPos) {
  int k = txt.indexOf(key, from);
  if (k < 0) return false;
  int c = txt.indexOf(':', k);
  if (c < 0) return false;
  int p = c + 1;
  while (p < (int)txt.length() && (txt[p] == ' ' || txt[p] == '\t' || txt[p] == '\r' || txt[p] == '\n')) p++;
  int e = p;
  while (e < (int)txt.length()) {
    char ch = txt[e];
    if ((ch >= '0' && ch <= '9') || ch == '-' || ch == '+' || ch == '.' || ch == 'e' || ch == 'E') e++;
    else break;
  }
  if (e <= p) return false;
  out = txt.substring(p, e).toFloat();
  nextPos = e;
  return isfinite(out);
}

bool parseMissionJson(const String &txt) {
  missionWpCount = 0;
  missionCurrentWp = 0;
  missionLoaded = false;
  int pos = 0;
  while (missionWpCount < MISSION_MAX_WP) {
    float lat = 0.0f, lon = 0.0f;
    int next = 0;
    if (!missionFindNumber(txt, "\"lat\"", pos, lat, next)) break;
    if (!missionFindNumber(txt, "\"lon\"", next, lon, next)) break;
    if (lat > -90.0f && lat < 90.0f && lon > -180.0f && lon < 180.0f) {
      missionWp[missionWpCount].lat = lat;
      missionWp[missionWpCount].lon = lon;
      missionWp[missionWpCount].speed = 0.0f;
      missionWp[missionWpCount].holdS = 0.0f;
      missionWpCount++;
    }
    pos = next;
  }
  missionLoaded = missionWpCount > 0;
  missionStatusText = missionLoaded ? "loaded" : "no waypoints";
  return missionLoaded;
}

bool loadMissionFromStorage() {
  if (!SPIFFS.exists(MISSION_FILE_PATH)) {
    missionStatusText = "no mission file";
    return false;
  }
  File f = SPIFFS.open(MISSION_FILE_PATH, FILE_READ);
  if (!f) {
    missionStatusText = "mission file open failed";
    return false;
  }
  String txt = f.readString();
  f.close();
  bool ok = parseMissionJson(txt);
  logf("Mission load for executor: ok=%d wp=%u", ok, missionWpCount);
  return ok;
}

void missionStop(const char *reason) {
  missionRunning = false;
  missionPaused = false;
  missionUserPaused = false;
  missionAutoPaused = false;
  missionPulseOn = false;
  missionCmdThrottle = 0.0f;
  missionCmdBrake = 0.0f;
  missionCmdSteer = 0.0f;
  missionCmdGear = 1;
  missionStatusText = reason ? reason : "stopped";
  logf("MISSION STOP: %s", missionStatusText.c_str());
}

void updateMissionNavigation() {
  missionLastUpdateMs = millis();
  missionCurrentSpeedKmh = gps.gSpeedMS * 3.6f;

  if (!missionRunning) {
    missionCmdThrottle = 0.0f;
    missionCmdBrake = 0.0f;
    missionCmdSteer = 0.0f;
    missionPulseOn = false;
    return;
  }

  uint32_t gpsAge = gps.lastPvtMs ? (millis() - gps.lastPvtMs) : 999999UL;

  if (!gps.valid || !gps.fix) {
    missionApplyPause(true, "NO GPS FIX");
    return;
  }

  if (gpsAge > MISSION_GPS_TIMEOUT_MS) {
    missionApplyPause(true, "GPS AGE");
    return;
  }

  if (!canCompassOk) {
    missionApplyPause(true, "NO COMPASS");
    return;
  }

  if (missionUserPaused) {
    missionApplyPause(false, "");
    return;
  }

  missionApplyPause(false, "");
  missionFailsafe = false;

  if (!missionLoaded || missionWpCount == 0) {
    missionStop("mission no waypoints");
    return;
  }

  if (missionCurrentWp >= missionWpCount) {
    missionCompleted = true;
    missionStop("mission completed");
    missionStatusText = "completed, waiting";
    return;
  }

  MissionWp &wp = missionWp[missionCurrentWp];

  missionDistanceToWpM = missionDistanceM(gps.lat, gps.lon, wp.lat, wp.lon);
  missionBearingToWpDeg = missionBearingDeg(gps.lat, gps.lon, wp.lat, wp.lon);

  float lineBearing = missionBearingDeg(missionLegStartLat, missionLegStartLon, wp.lat, wp.lon);
  missionCrossTrackM = missionCrossTrackErrorM(missionLegStartLat, missionLegStartLon, wp.lat, wp.lon, gps.lat, gps.lon);

  float lineCorrectionDeg = constrain(-missionCrossTrackM * missionLineGainDegPerM, -45.0f, 45.0f);
  float desiredBearing = lineBearing + lineCorrectionDeg;
  while (desiredBearing < 0.0f) desiredBearing += 360.0f;
  while (desiredBearing >= 360.0f) desiredBearing -= 360.0f;

  missionHeadingErrorDeg = missionAngleErrorDeg(desiredBearing, canCompassHeadingDeg);

  if (missionDistanceToWpM <= MISSION_WP_RADIUS_M) {
    missionCurrentWp++;
    logf("MISSION WP reached: %u/%u", missionCurrentWp, missionWpCount);

    missionLegStartLat = gps.lat;
    missionLegStartLon = gps.lon;

    if (missionCurrentWp >= missionWpCount) {
      missionCompleted = true;
      missionStop("mission completed");
      missionStatusText = "completed, waiting";
      return;
    }

    wp = missionWp[missionCurrentWp];
    missionDistanceToWpM = missionDistanceM(gps.lat, gps.lon, wp.lat, wp.lon);
    missionBearingToWpDeg = missionBearingDeg(gps.lat, gps.lon, wp.lat, wp.lon);
    missionCrossTrackM = 0.0f;
    desiredBearing = missionBearingToWpDeg;
    missionHeadingErrorDeg = missionAngleErrorDeg(desiredBearing, canCompassHeadingDeg);
  }

  missionCmdSteer = constrain(missionHeadingErrorDeg / missionSteerFullErrorDeg, -1.0f, 1.0f);

  float absErr = fabsf(missionHeadingErrorDeg);
  if (absErr > missionTurnOnlyErrorDeg) {
    missionCmdThrottle = 0.0f;
    missionCmdBrake = 0.0f;
    missionPulseOn = false;
    missionStatusText = "turning to line";
    return;
  }

  float maxThrottle = constrain(missionThrottlePct / 100.0f, 0.0f, 0.60f);
  float targetSpeed = max(0.1f, missionTargetSpeedKmh);

  uint32_t periodMs = (uint32_t)constrain(missionPulsePeriodS * 1000.0f, 1000.0f, 10000.0f);
  uint32_t onMs = (uint32_t)((float)periodMs * constrain(missionPulseDutyPct, 0.0f, 100.0f) / 100.0f);
  uint32_t phase = missionStartedMs ? ((millis() - missionStartedMs) % periodMs) : 0;

  missionPulseOn = (phase < onMs);

  if (missionCurrentSpeedKmh >= targetSpeed) {
    missionCmdThrottle = 0.0f;
    missionPulseOn = false;
    missionStatusText = "speed limit";
  } else {
    missionCmdThrottle = missionPulseOn ? maxThrottle : 0.0f;
    missionStatusText = missionPulseOn ? "pulse throttle" : "pulse pause";
  }

  missionCmdBrake = 0.0f;
  missionCmdGear = 1;
}

void handleMissionConfig() {
  if (server.hasArg("thr")) missionThrottlePct = constrain(server.arg("thr").toFloat(), 0.0f, 60.0f);
  if (server.hasArg("spd")) missionTargetSpeedKmh = constrain(server.arg("spd").toFloat(), 0.1f, 30.0f);
  if (server.hasArg("per")) missionPulsePeriodS = constrain(server.arg("per").toFloat(), 1.0f, 10.0f);
  if (server.hasArg("duty")) missionPulseDutyPct = constrain(server.arg("duty").toFloat(), 0.0f, 100.0f);
  if (server.hasArg("turn")) missionTurnOnlyErrorDeg = constrain(server.arg("turn").toFloat(), 5.0f, 120.0f);
  if (server.hasArg("gain")) missionLineGainDegPerM = constrain(server.arg("gain").toFloat(), 0.0f, 20.0f);

  server.send(200, "application/json; charset=utf-8",
              "{\"ok\":true,\"thr\":" + String(missionThrottlePct, 1) +
              ",\"spd\":" + String(missionTargetSpeedKmh, 1) +
              ",\"per\":" + String(missionPulsePeriodS, 1) +
              ",\"duty\":" + String(missionPulseDutyPct, 1) +
              ",\"turn\":" + String(missionTurnOnlyErrorDeg, 1) +
              ",\"gain\":" + String(missionLineGainDegPerM, 1) + "}");
}

void handleMissionRunStart() {
  if (!loadMissionFromStorage()) {
    server.send(400, "application/json; charset=utf-8", "{\"ok\":false,\"error\":\"no mission\"}");
    return;
  }
  uint32_t gpsAge = gps.lastPvtMs ? (millis() - gps.lastPvtMs) : 999999UL;
  if (!gps.valid || !gps.fix || gpsAge > MISSION_GPS_TIMEOUT_MS) {
    server.send(409, "application/json; charset=utf-8", "{\"ok\":false,\"error\":\"gps not ready\"}");
    return;
  }
  if (!canCompassOk) {
    server.send(409, "application/json; charset=utf-8", "{\"ok\":false,\"error\":\"compass not ready\"}");
    return;
  }

  missionCurrentWp = 0;
  missionRunning = true;
  missionPaused = false;
  missionUserPaused = false;
  missionAutoPaused = false;
  missionCompleted = false;
  missionFailsafe = false;
  missionStartedMs = millis();
  missionLegStartLat = gps.lat;
  missionLegStartLon = gps.lon;
  missionStatusText = "running";
  logf("MISSION START: wp=%u", missionWpCount);
  server.send(200, "application/json; charset=utf-8", "{\"ok\":true,\"running\":true,\"wp\":" + String(missionWpCount) + "}");
}

void handleMissionRunPause() {
  if (missionRunning) {
    missionUserPaused = !missionUserPaused;
    missionPaused = missionUserPaused || missionAutoPaused;
    missionStatusText = missionUserPaused ? "paused: user" : "running";
  }
  server.send(200, "application/json; charset=utf-8", "{\"ok\":true,\"paused\":" + String(missionPaused ? "true" : "false") + "}");
}

void handleMissionRunStop() {
  missionStop("stopped by user");
  server.send(200, "application/json; charset=utf-8", "{\"ok\":true,\"running\":false}");
}


// ===================== MISSION STORAGE =====================

bool setupMissionStorage() {
  bool ok = SPIFFS.begin(true);
  if (ok) {
    logf("SPIFFS started, mission file: %s", MISSION_FILE_PATH);
  } else {
    logf("SPIFFS start failed");
  }
  return ok;
}

void handleMissionSave() {
  String body = server.arg("plain");
  if (body.length() < 10 || body.indexOf("\"waypoints\"") < 0) {
    server.send(400, "text/plain; charset=utf-8", "Некоректний mission JSON");
    return;
  }

  File f = SPIFFS.open(MISSION_FILE_PATH, FILE_WRITE);
  if (!f) {
    server.send(500, "text/plain; charset=utf-8", "Не вдалося відкрити файл для запису");
    return;
  }

  size_t written = f.print(body);
  f.close();

  if (written != body.length()) {
    server.send(500, "text/plain; charset=utf-8", "Помилка запису mission JSON");
    return;
  }

  logf("Mission saved to SPIFFS: %u bytes", (unsigned)written);
  server.send(200, "application/json; charset=utf-8", "{\"ok\":true,\"saved\":true,\"bytes\":" + String(written) + "}");
}

void handleMissionLoad() {
  if (!SPIFFS.exists(MISSION_FILE_PATH)) {
    server.send(404, "application/json; charset=utf-8", "{\"ok\":false,\"error\":\"no mission\"}");
    return;
  }

  File f = SPIFFS.open(MISSION_FILE_PATH, FILE_READ);
  if (!f) {
    server.send(500, "application/json; charset=utf-8", "{\"ok\":false,\"error\":\"open failed\"}");
    return;
  }

  server.streamFile(f, "application/json; charset=utf-8");
  f.close();
}

void handleMissionDelete() {
  bool existed = SPIFFS.exists(MISSION_FILE_PATH);
  bool ok = true;

  if (existed) {
    ok = SPIFFS.remove(MISSION_FILE_PATH);
  }

  if (ok) {
    logf("Mission deleted from SPIFFS, existed=%s", existed ? "YES" : "NO");
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true,\"deleted\":true}");
  } else {
    server.send(500, "application/json; charset=utf-8", "{\"ok\":false,\"error\":\"delete failed\"}");
  }
}



void handleMissionPlannerPage() {
  String h;
  h.reserve(24000);

  h += "<!doctype html><html><head><meta charset='utf-8'>";
  h += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  h += "<title>QuadRC Mission Planner</title>";
  h += "<link rel='stylesheet' href='https://unpkg.com/leaflet@1.9.4/dist/leaflet.css'>";
  h += "<style>";
  h += String(":root{--video-frame-w:") + String(MP_VIDEO_FRAME_W) + "px;--video-frame-h:" + String(MP_VIDEO_FRAME_H) + "px;}";
  h += "html,body{height:100%;margin:0;background:#101010;color:#eee;font-family:Arial,sans-serif;overflow:hidden}";
  h += "#wrap{display:grid;grid-template-columns:1fr 460px;height:100%}";
  h += "#map{height:100%;width:100%;background:#090909}";
  h += "#side{background:#181818;border-left:1px solid #444;padding:10px;overflow:auto}";
  h += ".card{border:1px solid #444;border-radius:8px;background:#202020;margin:0 0 10px 0;padding:8px}";
  h += ".mono{font-family:Consolas,monospace;font-size:13px;white-space:pre}.card .mono{overflow-x:hidden}.ok{color:#6f6}.bad{color:#f66}.warn{color:#fc6}";
  h += "button{background:#286;color:white;border:1px solid #7fa;border-radius:5px;padding:6px 9px;margin:3px;cursor:pointer}";
  h += "button.danger{background:#722;border-color:#f99}button.active{background:#6a4;border-color:#cf8}.small{font-size:12px;opacity:.85}";
  h += "#hud{position:absolute;z-index:900;left:12px;top:12px;width:var(--video-frame-w);height:calc(var(--video-frame-h) + 48px);background:transparent;overflow:visible;color:#7cff7c}";
  h += "#hud input,#hud button{font-size:16px;padding:7px;border-radius:8px;border:1px solid #555;background:#222;color:#fff}#hud button{background:#274;border-color:#4a7;cursor:pointer}.mpVideoBlock{width:var(--video-frame-w);max-width:100%}.camview{position:relative;display:block;width:var(--video-frame-w);height:var(--video-frame-h);max-width:100%;background:#111;border:1px solid #555;border-radius:12px;overflow:hidden}.camimg,.camframe{position:absolute;inset:0;width:100%;height:100%;background:#111;border:0;border-radius:0;overflow:hidden;z-index:1}.mainCrosshair{position:absolute;z-index:24;left:50%;top:50%;width:100px;height:100px;transform:translate(-50%,-50%);color:#99ff99;filter:drop-shadow(0 0 7px rgba(0,0,0,.75));pointer-events:none}.mainCrosshair .ch{position:absolute;background:currentColor;border-radius:999px;box-shadow:0 0 10px currentColor}.mainCrosshair .dot{left:50%;top:50%;width:3px;height:3px;transform:translate(-50%,-50%)}.mainCrosshair .h{height:3px;top:50%;transform:translateY(-50%)}.mainCrosshair .v{width:3px;left:50%;transform:translateX(-50%)}.mainCrosshair .left{left:0;right:calc(50% + 30px)}.mainCrosshair .right{right:0;left:calc(50% + 30px)}.mainCrosshair .top{top:0;bottom:calc(50% + 30px)}.mainCrosshair .bottom{bottom:0;top:calc(50% + 30px)}.batOverlay{position:absolute;z-index:20;top:10px;right:12px;padding:0;font-size:18px;font-weight:bold;background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}.fuelOverlay{position:absolute;z-index:23;right:12px;bottom:12px;width:20%;min-width:118px;max-width:180px;height:22px;font-size:12px;font-weight:bold;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}.fuelText{position:absolute;left:0;right:0;top:0;text-align:center;line-height:1}.fuelBar{position:absolute;left:0;right:0;bottom:0;height:10px;border:1px solid currentColor;border-radius:3px;background:rgba(0,0,0,.45);overflow:hidden}.fuelFill{height:100%;width:0%;background:currentColor;opacity:.88;border-radius:2px}.linkOverlay{position:absolute;z-index:20;top:8px;left:10px;padding:0;font-size:14px;font-weight:bold;line-height:1.12;background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}.compassOverlay{position:absolute;z-index:21;left:0;right:0;top:8px;margin:auto;width:82%;max-width:560px;text-align:center;font-size:16px;font-weight:bold;background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}.compassHdg{font-size:18px;line-height:1.0;margin-bottom:6px}.compassTapeBox{position:relative;height:20px;overflow:hidden}.compassCenter{position:absolute;left:50%;top:2px;bottom:2px;width:2px;background:currentColor;opacity:.8}.linkOverlay,.batOverlay,.fuelOverlay,.rollOverlay,.pitchOverlay,.compassOverlay{pointer-events:none}.compassTape{position:relative;height:20px;font-size:12px;font-weight:bold;opacity:.9;white-space:nowrap}.compassMark{position:absolute;top:0;transform:translateX(-50%)}.compassTick{position:absolute;bottom:0;width:1px;height:4px;background:currentColor;opacity:.65;transform:translateX(-50%)}.compassTick.major{height:7px;width:2px;opacity:.85}.pitchOverlay{position:absolute;z-index:23;right:8px;top:76px;width:30px;height:190px;background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85);overflow:hidden}.pitchTape{position:relative;width:100%;height:100%;font-size:12px;font-weight:bold}.pitchMark{position:absolute;right:15px;transform:translateY(-50%);white-space:nowrap}.pitchTick{position:absolute;right:0;width:9px;height:1px;background:currentColor;opacity:.65}.pitchTick.major{width:15px;height:2px;opacity:.85}.pitchCenter{position:absolute;right:0;top:50%;width:22px;height:2px;background:#e22}.rollOverlay{position:absolute;z-index:22;left:50%;bottom:23px;width:520px;height:58px;transform:translateX(-50%);background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85);overflow:hidden}.rollSvg{width:100%;height:100%;overflow:visible}.rollText{font-size:14px;font-weight:bold;fill:currentColor}.rollLine{stroke:currentColor;stroke-width:1.5;opacity:.9}.rollLine.minor{stroke-width:1;opacity:.65}.rollPointer{fill:#d22;stroke:#d22}.mpCamButtons{margin:6px 0}.missionPanel{position:absolute;z-index:900;left:12px;top:452px;width:640px;box-sizing:border-box;border:1px solid #444;border-radius:8px;background:rgba(24,24,24,.92);padding:8px;font-family:Arial,sans-serif}.missionPanel input[type=range]{width:250px}";
  h += "#topbar{position:absolute;z-index:910;left:670px;right:12px;top:12px;background:rgba(0,0,0,.70);border-radius:8px;padding:8px 10px;font-family:Consolas,monospace;font-size:14px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}";
  h += ".wpitem{border-bottom:1px solid #333;padding:4px 0}";
  h += "textarea{width:100%;height:130px;background:#111;color:#ddd;border:1px solid #555;border-radius:6px;font-family:Consolas,monospace}";
  h += "</style></head><body>";

  h += "<div id='wrap'><div style='position:relative'><div id='map'></div><div id='hud'><div class='mpVideoBlock'><div class='mpCamButtons'><button type='button' id='mpCamStartStream'>Стрім</button> <button type='button' id='mpCamStop'>Зупинити</button> <span id='mpCamState' class='mono'></span></div><div class='camview'><div id='mpLinkOverlay' class='linkOverlay ok'>GPS --<br>RSSI1 --<br>RSSI2 --<br>LQ --<br>SNR --</div><div id='mpBatOverlay' class='batOverlay ok'>--.-- V&nbsp;&nbsp;--%</div><div id='mpFuelOverlay' class='fuelOverlay bad'><div id='mpFuelText' class='fuelText'>FUEL 0%</div><div class='fuelBar'><div id='mpFuelFill' class='fuelFill'></div></div></div><div id='mpRollOverlay' class='rollOverlay bad'><svg id='mpRollSvg' class='rollSvg' viewBox='0 0 520 58'></svg></div><div id='mpPitchOverlay' class='pitchOverlay bad'><div id='mpPitchTape' class='pitchTape'></div><div class='pitchCenter'></div></div><div id='mpCompassOverlay' class='compassOverlay ok'><div id='mpCompassHdg' class='compassHdg'>HDG ---°</div><div class='compassTapeBox'><div id='mpCompassTape' class='compassTape'></div><div class='compassCenter'></div></div></div><div id='mpMainCrosshair' class='mainCrosshair'><div class='ch h left'></div><div class='ch h right'></div><div class='ch v top'></div><div class='ch v bottom'></div><div class='ch dot'></div></div><iframe id='mpCamFrame' class='camframe' style='display:none;overflow:hidden' scrolling='no' allow='autoplay; fullscreen' referrerpolicy='no-referrer'></iframe></div></div></div><div id='missionPanel' class='missionPanel'><b>Виконання місії</b><div id='missionRun' class='mono'>mission: --</div><button onclick='missionRunStart()'>START MISSION</button><button onclick='missionRunPause()'>PAUSE/RESUME</button><button onclick='missionRunStop()' class='danger'>STOP MISSION</button><div style='margin-top:8px'>Газ % <input id='mThr' type='range' min='0' max='60' step='1' value='18' oninput='missionConfigChanged()'> <span id='mThrV'>18</span>%</div><div>Цільова швидкість GPS <input id='mSpd' type='range' min='0.5' max='30' step='0.5' value='5' oninput='missionConfigChanged()'> <span id='mSpdV'>5</span> km/h</div><div>Період імпульсу <input id='mPer' type='range' min='1' max='10' step='0.5' value='3' oninput='missionConfigChanged()'> <span id='mPerV'>3</span> s</div><div>Газ увімкнено <input id='mDuty' type='range' min='0' max='100' step='5' value='35' oninput='missionConfigChanged()'> <span id='mDutyV'>35</span>% циклу</div><div>Поворот без газу якщо error &gt; <input id='mTurn' type='range' min='5' max='120' step='5' value='45' oninput='missionConfigChanged()'> <span id='mTurnV'>45</span>°</div><button onclick='sendMissionConfig()'>Застосувати параметри місії</button></div><div id='topbar'>loading...</div></div>";
  h += "<div id='side'>";
  h += "<h2>QuadRC Mission Planner</h2>";
  h += "<div class='card'><b>Стан</b><div id='state' class='mono'>--</div></div>";
  h += "<div class='card'><b>Карта</b>";
  h += "<button onclick='centerOnGps=true'>Центрувати по GPS</button><button onclick='map.zoomIn()'>+</button><button onclick='map.zoomOut()'>-</button><br>";
  h += "<button id='layerSat' onclick=\"setMapLayer('sat')\">Спутник</button><button id='layerRoad' onclick=\"setMapLayer('road')\">Дороги</button><button id='layerHybrid' onclick=\"setMapLayer('hybrid')\">Гибрид</button></div>";
  h += "<div class='card'><b>Waypoints</b><div id='wps' class='mono'></div><button onclick='clearWps()' class='danger'>Очистити точки</button><button onclick='downloadMission()'>Експорт JSON</button><br><label class='small'>Імпорт JSON з файлу: <input id='missionFile' type='file' accept='.json,application/json'></label><br><button onclick='importMissionFromTextarea()'>Завантажити з поля Mission JSON</button><br><button onclick='saveMissionToController()'>Зберегти місію в контролер</button><button onclick='loadMissionFromController()'>Завантажити з контролера</button><button onclick='deleteMissionFromController()' class='danger'>Очистити в контролері</button><div id='missionStore' class='mono'>storage: --</div></div>";
  h += "<textarea id='missionText' style='display:none'></textarea>";
  h += "</div></div>";

  h += "<script src='https://unpkg.com/leaflet@1.9.4/dist/leaflet.js'></script>";
  h += "<script>";
  h += "let map=L.map('map',{zoomControl:false}).setView([48.45,35.05],18);";
  h += "let esriSat=L.tileLayer('https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/{z}/{y}/{x}',{maxZoom:20,attribution:'Esri'});";
  h += "let esriLabels=L.tileLayer('https://services.arcgisonline.com/ArcGIS/rest/services/Reference/World_Boundaries_and_Places/MapServer/tile/{z}/{y}/{x}',{maxZoom:20,attribution:'Esri labels'});";
  h += "let esriRoads=L.tileLayer('https://services.arcgisonline.com/ArcGIS/rest/services/Reference/World_Transportation/MapServer/tile/{z}/{y}/{x}',{maxZoom:20,attribution:'Esri roads'});";
  h += "let osm=L.tileLayer('https://tile.openstreetmap.org/{z}/{x}/{y}.png',{maxZoom:20,attribution:'OpenStreetMap'});";
  h += "let activeLayers=[];let mapLayer='hybrid';";
  h += "let rover=L.circleMarker([48.45,35.05],{radius:8,color:'#000',weight:2,fillColor:'#00ff66',fillOpacity:1}).addTo(map);";
  h += "let track=L.polyline([],{weight:3,color:'#00ff66'}).addTo(map);";
  h += "let wpLayer=L.layerGroup().addTo(map);let wpLine=L.polyline([],{weight:3,color:'#ffcc00',dashArray:'8,6'}).addTo(map);";
  h += "let wps=[];let centerOnGps=true;";
  h += "function setMapLayer(m){mapLayer=m;activeLayers.forEach(l=>map.removeLayer(l));activeLayers=[];['Sat','Road','Hybrid'].forEach(n=>{let e=document.getElementById('layer'+n);if(e)e.className='';});let id=m=='sat'?'layerSat':m=='road'?'layerRoad':'layerHybrid';let b=document.getElementById(id);if(b)b.className='active';if(m=='road'){activeLayers=[osm];}else if(m=='sat'){activeLayers=[esriSat];}else{activeLayers=[esriSat,esriRoads,esriLabels];}activeLayers.forEach(l=>l.addTo(map));}";
  h += "function redrawWps(){wpLayer.clearLayers();let pts=[];wps.forEach((w,i)=>{let p=[w.lat,w.lon];pts.push(p);L.circleMarker(p,{radius:9,color:'#000',weight:2,fillColor:'#ffcc00',fillOpacity:1}).addTo(wpLayer).bindTooltip(String(i+1),{permanent:true,direction:'right',className:'wpTip'});});wpLine.setLatLngs(pts);document.getElementById('wps').textContent='Точок: '+wps.length;}";
  h += "function clearWps(){wps=[];redrawWps();updateMissionText()}";
  h += "function missionObject(){return {version:1,type:'quadrc_waypoints',created_ms:Date.now(),waypoints:wps};}";
  h += "function updateMissionText(){document.getElementById('missionText').value=JSON.stringify(missionObject(),null,2)}";
  h += "function missionFileName(){let d=new Date();let p=n=>String(n).padStart(2,'0');return 'mission_'+d.getFullYear()+'-'+p(d.getMonth()+1)+'-'+p(d.getDate())+'_'+p(d.getHours())+'-'+p(d.getMinutes())+'-'+p(d.getSeconds())+'.json';}function downloadMission(){updateMissionText();let blob=new Blob([document.getElementById('missionText').value],{type:'application/json'});let a=document.createElement('a');a.href=URL.createObjectURL(blob);a.download=missionFileName();document.body.appendChild(a);a.click();setTimeout(()=>{URL.revokeObjectURL(a.href);a.remove();},500);}";
  h += "function importMissionText(txt){let ms=document.getElementById('missionStore');try{let m=JSON.parse(txt);if(!m.waypoints||!Array.isArray(m.waypoints))throw new Error('no waypoints');wps=m.waypoints.filter(w=>isFinite(w.lat)&&isFinite(w.lon)).map(w=>({lat:Number(w.lat),lon:Number(w.lon),hold_s:Number(w.hold_s||0),speed:Number(w.speed||0)}));redrawWps();updateMissionText();if(ms)ms.textContent='import: OK, points='+wps.length;}catch(e){if(ms)ms.textContent='import error: '+e.message;alert('Помилка імпорту mission JSON: '+e.message);}}function importMissionFromTextarea(){importMissionText(document.getElementById('missionText').value);}";
  h += "async function saveMissionToController(){updateMissionText();let ms=document.getElementById('missionStore');try{let r=await fetch('/mission/save',{method:'POST',headers:{'Content-Type':'application/json'},body:document.getElementById('missionText').value});let t=await r.text();ms.textContent='storage save: '+r.status+' '+t;}catch(e){ms.textContent='storage save error: '+e.message;}}";
  h += "async function loadMissionFromController(){let ms=document.getElementById('missionStore');try{let r=await fetch('/mission/load',{cache:'no-store'});if(!r.ok){ms.textContent='storage load: '+r.status;return;}let t=await r.text();importMissionText(t);ms.textContent='storage load: OK';}catch(e){ms.textContent='storage load error: '+e.message;}}";
  h += "async function deleteMissionFromController(){let ms=document.getElementById('missionStore');try{let r=await fetch('/mission/delete',{method:'POST'});let t=await r.text();ms.textContent='storage delete: '+r.status+' '+t;}catch(e){ms.textContent='storage delete error: '+e.message;}}async function missionRunCmd(url){let e=document.getElementById('missionRun');try{let r=await fetch(url,{method:'POST'});let t=await r.text();e.textContent='cmd '+url+': '+r.status+' '+t;}catch(x){e.textContent='cmd error: '+x.message;}}function missionRunStart(){missionRunCmd('/mission/run_start')}function missionRunPause(){missionRunCmd('/mission/run_pause')}function missionRunStop(){missionRunCmd('/mission/run_stop')}function missionConfigChanged(){['Thr','Spd','Per','Duty','Turn'].forEach(n=>{let e=document.getElementById('m'+n),v=document.getElementById('m'+n+'V');if(e&&v)v.textContent=e.value;});}async function sendMissionConfig(){missionConfigChanged();let p=new URLSearchParams();p.set('thr',document.getElementById('mThr').value);p.set('spd',document.getElementById('mSpd').value);p.set('per',document.getElementById('mPer').value);p.set('duty',document.getElementById('mDuty').value);p.set('turn',document.getElementById('mTurn').value);let e=document.getElementById('missionRun');try{let r=await fetch('/mission/config',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:p});let t=await r.text();e.textContent='config: '+r.status+' '+t;}catch(x){e.textContent='config error: '+x.message;}}";
  h += R"MPJS(
const mpCompassDirs=['N','NE','E','SE','S','SW','W','NW'];
function mpAngDiff(a,b){
  let d=((a-b+540)%360)-180;
  return d;
}

function mpUpdateCompassTape(hdg,ok){
  let tape=document.getElementById('mpCompassTape');
  if(!tape)return;
  if(!ok){
    tape.innerHTML='<span class="compassMark" style="left:50%">---</span>';
    return;
  }
  let w=tape.parentElement?tape.parentElement.clientWidth:400;
  let pxPerDeg=w/90;
  let html='';
  for(let a=-360;a<=720;a+=5){
    let d=mpAngDiff(a,hdg);
    if(Math.abs(d)<=100){
      let left=50+(d*pxPerDeg*100/w);
      let major=((Math.round(a)%45+45)%45)==0;
      html+='<span class="compassTick '+(major?'major':'')+'" style="left:'+left.toFixed(2)+'%"></span>';
    }
  }
  for(let cycle=-1;cycle<=1;cycle++){
    for(let i=0;i<8;i++){
      let a=i*45+cycle*360;
      let d=mpAngDiff(a,hdg);
      if(Math.abs(d)<=100){
        let left=50+(d*pxPerDeg*100/w);
        html+='<span class="compassMark" style="left:'+left.toFixed(2)+'%">'+mpCompassDirs[i]+'</span>';
      }
    }
  }
  tape.innerHTML=html;
}

function mpUpdatePitchTape(pitch,ok){
  let box=document.getElementById('mpPitchOverlay');
  let tape=document.getElementById('mpPitchTape');
  if(!box||!tape)return;
  box.className='pitchOverlay '+(ok?'ok':'bad');
  if(!ok){
    tape.innerHTML='';
    return;
  }
  let h=tape.clientHeight||210;
  let pxPerDeg=h/40;
  let html='';
  for(let a=-90;a<=90;a+=5){
    let d=a-pitch;
    if(Math.abs(d)<=30){
      let top=50-(d*pxPerDeg*100/h);
      let major=(Math.round(a)%10)==0;
      html+='<span class="pitchTick '+(major?'major':'')+'" style="top:'+top.toFixed(2)+'%"></span>';
      if(major){
        html+='<span class="pitchMark" style="top:'+top.toFixed(2)+'%">'+a+'</span>';
      }
    }
  }
  tape.innerHTML=html;
}


function mpXB2Icon(){
  return `<svg viewBox='0 8.8 32 14.2' aria-hidden='true' style='display:inline-block;width:1.65em;height:0.74em;vertical-align:-0.02em;margin:0 0.18em 0 0.04em'><path d='M31.937 9.287c-0.011 0-0.016-0.005-0.020-0.005-0.011 0-0.021 0.005-0.032 0.011-20.172 2.031-29.651 10.801-31.885 12.959l0.297 0.468h3.525c9.161-9.213 21.541-12.271 28.089-13.276l0.005 0.005c0.004 0 0.009-0.011 0.015-0.011 0.037-0.005 0.068-0.036 0.068-0.077 0-0.037-0.027-0.063-0.063-0.073zM0.505 14.011l-0.213 0.401 4.328 3.156c0.875-0.511 1.771-0.984 2.683-1.432l-2.901-2.125zM10.125 18.197c-0.719 0.532-1.448 1.095-2.235 1.756l3.803 2.765h3.943l0.167-0.359z' fill='currentColor'/></svg>`;
}
function mpBatteryOverlayHtml(j){
  let b1=`<span class='${j.battery_low?'bad':'ok'}'>B1 ${Number(j.battery_v||0).toFixed(2)} V ${Number(j.battery_percent||0).toFixed(0)}%</span>`;
  let b2=`<span class='${j.battery2_low?'bad':'ok'}'>${mpXB2Icon()}B2: ${Number(j.battery2_v||0).toFixed(2)} V ${Number(j.battery2_percent||0).toFixed(0)}%</span>`;
  return b1+`<span style='opacity:.78;margin:0 .18em'> | </span>`+b2;
}
function mpUpdateFuelOverlay(j){
  let fo=document.getElementById('mpFuelOverlay'),ff=document.getElementById('mpFuelFill'),ft=document.getElementById('mpFuelText');
  if(!fo||!ff||!ft)return;
  let diag=String(j.fuel_diag||'ADS_OFF');
  let sensorOk=!!j.fuel_sensor_ok;
  let pct=sensorOk?Math.max(0,Math.min(100,Number(j.fuel_percent)||0)):0;
  ff.style.width=pct.toFixed(0)+'%';
  let label='FUEL ';
  if(diag==='ADS_OFF')label='збій датчика ';
  else if(diag==='SENSOR_OPEN')label='обрив датчика ';
  else if(diag==='SENSOR_SHORT')label='КЗ на корпус ';
  ft.textContent=label+pct.toFixed(0)+'%';
  fo.className='fuelOverlay '+(!sensorOk||pct<15?'bad':(pct<30?'warn':'ok'));
}

function mpUpdateRollOverlay(roll,ok){
  let ro=document.getElementById('mpRollOverlay');
  let svg=document.getElementById('mpRollSvg');
  if(!ro||!svg)return;
  ro.className='rollOverlay '+(ok?'ok':'bad');
  if(!ok){
    svg.innerHTML='';
    return;
  }
  let cx=260,cy=275,r=255;
  let html='<path d="M '+(cx-r)+' '+cy+' A '+r+' '+r+' 0 0 1 '+(cx+r)+' '+cy+'" class="rollLine minor" fill="none"/>';
  for(let a=-60;a<=60;a+=5){
    let d=a-roll;
    if(Math.abs(d)<=70){
      let rad=d*Math.PI/180;
      let x1=cx+r*Math.sin(rad);
      let y1=cy-r*Math.cos(rad);
      let len=(a%10==0)?11:6;
      let x2=cx+(r-len)*Math.sin(rad);
      let y2=cy-(r-len)*Math.cos(rad);
      let cls=(a%10==0)?'rollLine':'rollLine minor';
      html+='<line x1="'+x1.toFixed(1)+'" y1="'+y1.toFixed(1)+'" x2="'+x2.toFixed(1)+'" y2="'+y2.toFixed(1)+'" class="'+cls+'"/>';
      if(a%10==0){
        let xt=cx+(r-24)*Math.sin(rad);
        let yt=cy-(r-24)*Math.cos(rad)+4;
        html+='<text x="'+xt.toFixed(1)+'" y="'+yt.toFixed(1)+'" text-anchor="middle" class="rollText">'+Math.abs(a)+'</text>';
      }
    }
  }
  html+='<polygon points="'+cx+',18 '+(cx-7)+',30 '+(cx+7)+',30" class="rollPointer"/>';
  svg.innerHTML=html;
}

const mpGo2rtcUrl='http://192.168.4.30:1984/webrtc.html?src=cam&media=video+audio';

function mpStartStream(){
  let fr=document.getElementById('mpCamFrame');
  let st=document.getElementById('mpCamState');
  if(fr){
    fr.style.display='block';
    fr.src=mpGo2rtcUrl;
  }
  if(st)st.textContent='';
}
function mpOpenGo2rtc(){
  let st=document.getElementById('mpCamState');
  window.open(mpGo2rtcUrl,'quadrc_go2rtc_mp');
  if(st)st.textContent='';
}
function mpStopCam(){
  let fr=document.getElementById('mpCamFrame');
  let st=document.getElementById('mpCamState');
  if(fr){
    fr.removeAttribute('src');
    fr.style.display='none';
  }
  if(st)st.textContent='';
}
function setupMpCamera(){
  let bStart=document.getElementById('mpCamStartStream');
  let bStop=document.getElementById('mpCamStop');
  if(bStart)bStart.onclick=mpStartStream;
  if(bStop)bStop.onclick=mpStopCam;
}

function updateMpVideoOverlay(s,g){
  let bo=document.getElementById('mpBatOverlay');
  let lo=document.getElementById('mpLinkOverlay');
  let gpsOk=(g.valid&&g.fresh&&g.fix);

  if(bo){
    bo.innerHTML=mpBatteryOverlayHtml(s);
    bo.className='batOverlay';
  }
  mpUpdateFuelOverlay(s);

  if(lo){
    if(s.link_stats_fresh){
      let gpsTxt=(gpsOk?'GPS FIX':'GPS NO FIX');
      lo.innerHTML=gpsTxt+'<br>RSSI1 -'+s.uplink_rssi_1+' dBm<br>RSSI2 -'+s.uplink_rssi_2+' dBm<br><span '+(s.uplink_lq<50?'class=bad':'')+'>LQ '+s.uplink_lq+'%</span><br>SNR '+s.uplink_snr+' dB';
      lo.className='linkOverlay '+(gpsOk?'ok':'bad');
    }else{
      let gpsTxt=(gpsOk?'GPS FIX':'GPS NO FIX');
      lo.innerHTML=gpsTxt+'<br>RSSI1 --<br>RSSI2 --<br>LQ --<br>SNR --';
      lo.className='linkOverlay '+(gpsOk?'ok':'bad');
    }
  }

  let co=document.getElementById('mpCompassOverlay');
  let ch=document.getElementById('mpCompassHdg');
  if(co&&ch){
    if(s.compass_seen){
      ch.textContent='HDG '+s.compass_heading.toFixed(0)+'°';
      co.className='compassOverlay '+(s.compass_ok?'ok':'bad');
      mpUpdateCompassTape(s.compass_heading,true);
    }else{
      ch.textContent='HDG ---°';
      co.className='compassOverlay bad';
      mpUpdateCompassTape(0,false);
    }
  }

  mpUpdatePitchTape(s.pitch_deg,s.attitude_ok);
  mpUpdateRollOverlay(s.roll_deg,s.attitude_ok);
}
map.on('click',e=>{wps.push({lat:e.latlng.lat,lon:e.latlng.lng,hold_s:0,speed:0});redrawWps();updateMissionText();});
)MPJS";
  h += "function setupMissionFileInput(){let inp=document.getElementById('missionFile');let ms=document.getElementById('missionStore');if(!inp){if(ms)ms.textContent='import input not found';return;}inp.addEventListener('change',e=>{let f=e.target.files&&e.target.files[0];if(!f){if(ms)ms.textContent='import: no file selected';return;}if(ms)ms.textContent='import file: '+f.name;let r=new FileReader();r.onload=()=>{importMissionText(r.result);};r.onerror=()=>{if(ms)ms.textContent='import read error';};r.readAsText(f);e.target.value='';});}";
  h += "async function upd(){try{let sr=await fetch('/status',{cache:'no-store'});let s=await sr.json();let gr=await fetch('/gps.json',{cache:'no-store'});let g=await gr.json();let ok=g.valid&&g.fresh&&g.fix;document.getElementById('topbar').innerHTML='Layer '+mapLayer+' | GPS '+(ok?'OK':'NO FIX')+' | '+g.lat.toFixed(7)+','+g.lon.toFixed(7)+' | '+g.speed_kmh.toFixed(1)+' km/h | HDG '+s.compass_heading.toFixed(0)+'°';document.getElementById('state').textContent='GPS valid='+g.valid+' fix='+g.fix+' type='+g.fixType+' SV='+g.numSV+' age='+g.age_ms+'ms\\nBAT='+s.battery_v.toFixed(2)+'V '+s.battery_percent.toFixed(0)+'%  B2='+s.battery2_v.toFixed(2)+'V '+s.battery2_percent.toFixed(0)+'%\\nFUEL='+s.fuel_percent.toFixed(0)+'% '+s.fuel_diag+'\\nHDG='+s.compass_heading.toFixed(1)+' compass='+s.compass_ok+'\\nPITCH='+s.pitch_deg.toFixed(1)+' ROLL='+s.roll_deg.toFixed(1)+'\\nCRSF='+s.crsf+' WEB='+s.web_control_enabled+' SAFE='+s.safe+'\\nMISSION='+s.mission_status+' run='+s.mission_running+' wp='+(s.mission_current_wp+1)+'/'+s.mission_wp_count+' dist='+s.mission_dist_m.toFixed(1)+' err='+s.mission_heading_error.toFixed(1);let mr=document.getElementById('missionRun');if(mr){mr.textContent='status='+s.mission_status+' running='+s.mission_running+' paused='+s.mission_paused+' completed='+s.mission_completed+' failsafe='+s.mission_failsafe+'\\nWP '+(s.mission_current_wp+1)+'/'+s.mission_wp_count+' dist='+s.mission_dist_m.toFixed(1)+'m bearing='+s.mission_bearing.toFixed(1)+'° err='+s.mission_heading_error.toFixed(1)+'°\\ncmd steer='+s.mission_cmd_steer.toFixed(2)+' throttle='+s.mission_cmd_throttle.toFixed(2)+' pulse='+s.mission_pulse_on+' speed='+s.mission_speed_kmh.toFixed(1)+'km/h xtrack='+s.mission_xtrack_m.toFixed(1)+'m gear='+s.mission_cmd_gear;}if(g.valid&&Math.abs(g.lat)>0.0001&&Math.abs(g.lon)>0.0001){let p=[g.lat,g.lon];rover.setLatLng(p);track.addLatLng(p);if(centerOnGps){map.setView(p,Math.max(map.getZoom(),18));centerOnGps=false;}}updateMpVideoOverlay(s,g);}catch(e){document.getElementById('topbar').innerHTML='ERROR '+e;}}";
  h += "setupMissionFileInput();missionConfigChanged();sendMissionConfig();setupMpCamera();setMapLayer('hybrid');redrawWps();updateMissionText();setInterval(upd,500);upd();";
  h += "</script></body></html>";

  server.send(200, "text/html; charset=utf-8", h);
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
    h += "<option value='" + String((int)i) + "'" + sel(ch == i) + ">CH" + String(i) + "</option>";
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

void addCompassOrientationSelect(String &h, const String &name, uint8_t orient) {
  h += "<select name='" + name + "'>";
  for (uint8_t i = 0; i <= COMPASS_ORIENT_MAX; i++) {
    h += "<option value='" + String((int)i) + "'" + sel(orient == i) + ">" + String((int)i) + ": " + String(compassOrientationName(i)) + "</option>";
  }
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


String htmlAdvancedPage() {
  String h;
  h.reserve(47000);
  h += "<!doctype html><html><head><meta charset='utf-8'>";
  h += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  h += "<title>QuadRC Advanced</title>";
  h += "<style>";
  h += "body{font-family:Arial,sans-serif;background:#111;color:#eee;margin:0;padding:14px}";
  h += "h1,h2{margin:10px 0}.card{background:#1d1d1d;border:1px solid #333;border-radius:12px;padding:12px;margin:10px 0}";
  h += "a{text-decoration:none}button{font-size:16px;padding:7px;border-radius:8px;border:1px solid #555;background:#274;color:#fff;cursor:pointer;margin:3px}";
  h += "input,select{font-size:16px;padding:7px;border-radius:8px;border:1px solid #555;background:#222;color:#fff}";
  h += "input:focus,select:focus,button:focus{outline:none;border-color:#6fbf92;box-shadow:0 0 0 2px rgba(111,191,146,.20),0 0 12px rgba(111,191,146,.14)}";
  h += "fieldset{border:1px solid rgba(111,191,146,.30);border-radius:14px;margin:10px 0;padding:12px;background:rgba(255,255,255,.018);box-shadow:inset 0 0 0 1px rgba(0,0,0,.22)}";
  h += "legend{padding:2px 9px;color:#9fd;background:#1d1d1d;border:1px solid rgba(111,191,146,.22);border-radius:999px;font-size:14px}";
  h += "input{width:120px}label{display:block;margin:7px 0}.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(260px,1fr));gap:10px}";
  h += ".ok{color:#6f6}.bad{color:#f66}.mono{font-family:Consolas,monospace;white-space:pre-wrap}.danger{background:#722;border-color:#a44}.ctlon{background:#286;border-color:#7fa}";
  h += "#fwFile{display:none}.filebtn{display:inline-block;font-size:16px;padding:9px 12px;border-radius:8px;border:1px solid #4a7;background:#274;color:#fff;cursor:pointer;margin-right:8px}.filename{display:inline-block;margin:8px 0;color:#9fd}";
  h += ".progress{width:100%;max-width:520px;height:24px;background:#292929;border:1px solid #555;border-radius:10px;overflow:hidden;margin-top:10px}.bar{height:100%;width:0%;background:#286;text-align:center;line-height:24px;color:#fff;transition:width .15s linear}";
  h += ".crsfGrid{display:grid;grid-template-columns:repeat(8,minmax(92px,1fr));gap:8px;margin-top:10px}.crsfCell{border:1px solid #555;border-radius:8px;background:#242424;padding:7px 8px;min-height:56px}.crsfCell b{display:block;color:#9fd;font-size:13px}.crsfCell span{font-family:Consolas,monospace;font-size:16px}.crsfCell em{display:block;color:#aaa;font-style:normal;font-size:12px;margin-top:3px}.crsfCell.bad{border-color:#944;background:#322}";
  h += "</style></head><body>";

  h += "<div class='card'><h2>AUTO RETURN</h2>";
  h += "<button id='returnBtnOnAdv' type='button' onclick='setAutoReturn(true)'>RETURN ON</button>";
  h += "<button id='returnBtnOffAdv' type='button' class='danger' onclick='setAutoReturn(false)'>RETURN OFF</button>";
  h += "<div id='returnModeAdv' class='mono'>RETURN: loading...</div>";
  h += "</div>";

  h += "<div class='card'><h2>Параметри AUTO RETURN</h2><div class='grid'>";
  h += "<label>Очікування втрати зв'язку, s <input id='arWait' type='number' step='1' min='10' max='900'></label>";
  h += "<label>GPS timeout, s <input id='arGps' type='number' step='0.5' min='1' max='15'></label>";
  h += "<label>Крок breadcrumb, m <input id='arStep' type='number' step='0.1' min='0.5' max='20'></label>";
  h += "<label>Мін. швидкість запису, m/s <input id='arMinSpeed' type='number' step='0.05' min='0' max='5'></label>";
  h += "<label>Мін. точок для старту <input id='arMinPts' type='number' step='1' min='2' max='50'></label>";
  h += "<label>Радіус точки, m <input id='arWpRad' type='number' step='0.1' min='1' max='20'></label>";
  h += "<label>Кут завершення розвороту, ° <input id='arTurnOk' type='number' step='1' min='5' max='90'></label>";
  h += "<label>Abort якщо розворот зсунувся, m <input id='arTurnAbort' type='number' step='0.5' min='1' max='20'></label>";
  h += "<label>Timeout розвороту, s <input id='arTurnMax' type='number' step='1' min='5' max='60'></label>";
  h += "<label>Період F/R розвороту, s <input id='arTurnPulse' type='number' step='0.1' min='0.2' max='5'></label>";
  h += "<label>Газ розвороту 0..0.6 <input id='arTurnThr' type='number' step='0.01' min='0' max='0.6'></label>";
  h += "<label>Газ руху 0..0.6 <input id='arFollowThr' type='number' step='0.01' min='0' max='0.6'></label>";
  h += "<label>Цільова швидкість, km/h <input id='arTargetSpeed' type='number' step='0.1' min='0.5' max='20'></label>";
  h += "<label>Період імпульсу, s <input id='arPulsePeriod' type='number' step='0.1' min='1' max='10'></label>";
  h += "<label>Газ увімкнено, % циклу <input id='arPulseDuty' type='number' step='1' min='0' max='100'></label>";
  h += "<label>Повний руль при помилці, ° <input id='arSteerFull' type='number' step='1' min='10' max='120'></label>";
  h += "<label>Корекція лінії, °/m <input id='arLineGain' type='number' step='0.1' min='0' max='20'></label>";
  h += "<label>Реальний рух <select id='arRealDrive'><option value='1'>так</option><option value='0'>ні, тільки розрахунок</option></select></label>";
  h += "</div><button type='button' onclick='saveAutoReturnConfig()'>Зберегти AUTO RETURN</button> <button type='button' onclick='loadAutoReturnConfig()'>Оновити з контролера</button>";
  h += "<div id='arCfgMsg' class='mono'>AUTO RETURN config: loading...</div></div>";

  h += "<div class='card'><b>Прошивка:</b> " + String(FW_NAME) + " " + String(FW_VERSION) + "<br><b>Дата/час збірки:</b> " + String(FW_BUILD_DATE) + " " + String(FW_BUILD_TIME) + "</div>";

  h += "<div class='card'><h2>Стан</h2>";
  h += "<div>Батарея 1: <b id='batv' class='ok'>--.-- V</b> <b id='batpct' class='ok'>--%</b> <span id='batrelay' class='mono'></span></div>";
  h += "<div>Батарея 2: <b id='bat2v' class='ok'>--.-- V</b> <b id='bat2pct' class='ok'>--%</b> <span id='bat2relay' class='mono'></span></div>";
  h += "<form method='POST' action='/battery_cal'><label>Фактична напруга батареї 1 по мультиметру, V <input type='number' step='0.01' min='1' max='60' name='real_v' placeholder='25.20'> <button type='submit'>Калібрувати батарею 1</button></label></form>";
  h += "<div class='mono' id='batcal'>BAT1 raw: --, k: --</div>";
  h += "<div class='mono' id='bat2cal'>BAT2 raw: --</div>";
  h += "<form method='POST' action='/mpu_cal'><button type='submit'>Калібрувати нахил / встановити нуль</button> <span class='mono' id='mpucal'> MPU: --</span></form>";
  h += "<div id='st' class='mono'>status: loading...</div></div>";

  h += "<div class='card'><h2>Companion computer</h2>";
  h += "<div class='mono'>P_ON relay: GPIO" + String(COMPANION_RELAY_PIN) + ", active LOW. Послідовність перезавантаження: натиснути 5 с → відпустити 3 с → натиснути 1 с → відпустити.</div>";
  h += "<button id='companionRebootBtn' type='button' class='danger' onclick='companionReboot()'>Перезавантажити companion computer</button>";
  h += "<div id='companionState' class='mono'>COMPANION: loading...</div></div>";

  h += "<div class='card'><h2>Калібрування компаса</h2>";
  h += "<div class='mono' id='compasscal'>compass: loading...</div>";
  h += "<form method='POST' action='/compass_orientation_set'><label>Орієнтація компаса ";
  addCompassOrientationSelect(h, "orient", compassOrientation);
  h += " <button type='submit'>Зберегти орієнтацію</button></label>";
  h += "<div class='mono'>Для монтажу стрілкою вниз виберіть один з режимів 'стрілка вниз'. Якщо HDG крутиться у протилежний бік — виберіть дзеркальний варіант і повторіть калібрування.</div></form>";
  h += "<form method='POST' action='/compass_cal_start' style='display:inline-block'><button type='submit'>Почати калібрування під час руху</button></form>";
  h += "<form method='POST' action='/compass_cal_save' style='display:inline-block'><button type='submit'>Зберегти калібрування</button></form>";
  h += "<form method='POST' action='/compass_cal_reset' style='display:inline-block'><button type='submit' class='danger'>Скинути калібрування</button></form>";
  h += "<form method='POST' action='/compass_heading_set'><label>Фактичний курс, ° <input type='number' step='0.1' min='0' max='359.9' name='actual_hdg' placeholder='0..359.9'> <button type='submit'>Зберегти корекцію курсу</button></label></form>";
  h += "</div>";

  h += "<div class='card'><h2>Логи</h2><div><a href='/logs' target='_blank'><button type='button'>Відкрити log.txt</button></a> <a href='/clear_logs' onclick='return confirm(\"Очистити лог?\")'><button type='button' class='danger'>Очистити лог</button></a></div><div class='mono'>Причина останнього reset: <span id='rr'>--</span><br>Датчик швидкості: УВІМКНЕНО. Вхід GPIO35, для open-collector датчика потрібна зовнішня підтяжка.<br>WDT основного циклу: 2000 мс.<br>Heartbeat timer: 2000 мс, RTC snapshot увімкнено. Під час OTA heartbeat тимчасово не перезапускає контролер.</div></div>";

  h += "<form method='POST' action='/save'>";
  h += "<div class='card'><h2>Призначення CRSF-каналів</h2><div class='grid'>";
  addMapBlock(h, "Кермо", "steering", cfg.steering);
  addMapBlock(h, "Газ", "throttle", cfg.throttle);
  addMapBlock(h, "Гальмо", "brake", cfg.brake);
  addMapBlock(h, "Передача F/N/R", "gear", cfg.gear);
  addMapBlock(h, "ARM / дозвіл роботи", "arm", cfg.arm);
  addMapBlock(h, "STOP / не використовується каналами", "stop", cfg.stop);
  addMapBlock(h, "Замок запалювання", "ignition", cfg.ignition);
  addMapBlock(h, "Стартер", "starter", cfg.starter);
  addMapBlock(h, "Переднє світло", "light", cfg.light);
  h += "</div></div>";

  h += "<div class='card'><h2>Монітор CRSF-каналів</h2>";
  h += "<div id='crsfMonInfo' class='mono'>CRSF: loading...</div>";
  h += "<div id='crsfMonGrid' class='crsfGrid'></div>";
  h += "<div class='mono'>Це сирі значення каналів саме CRSF-приймача у мкс, до перерахунку у кермо/газ/гальмо. Підпис під каналом береться з поточних призначень вище.</div></div>";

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
  h += "</div><p>Уніфікована схема: CH3 газ/гальмо від центру, CH4 кермо, CH6 запалювання/світло, CH8 передача, CH10 стартер, CH12 ARM. STOP не призначений на CRSF/TX12 канали.</p></div>";

  h += "<div class='card'><h2>Калібрування сервоприводів</h2><div class='mono'>Сервоприводи тут формуються через RMT: безперервний цикл 20 мс із імпульсом 500–2500 мкс. Для 180° серв зазвичай потрібен повний діапазон 500–2500 мкс. Якщо у пам’яті збережені старі 1000–2000 мкс, змініть їх вручну або зробіть скидання налаштувань.</div><div class='grid'>";
  addServoBlock(h, "Серво газу", "sv_throttle", cfg.servoThrottle);
  addServoBlock(h, "Серво гальма", "sv_brake", cfg.servoBrake);
  addServoBlock(h, "Серво передачі", "sv_gear", cfg.servoGear);
  h += "<fieldset><legend>Режим газу</legend>";
  h += "<label>Обробка входу "; addServoModeSelect(h, "throttle_mode", cfg.throttleInputMode); h += "</label>";
  h += "<div class='mono'>повний діапазон: min→center→max; від центру до краю: center→max; односторонній: min→max</div>";
  h += "</fieldset>";
  h += "<fieldset><legend>Режим гальма</legend>";
  h += "<input type='hidden' name='brake_mode' value='2'>";
  h += "<div class='mono'>Гальмо тепер пропорційне: нижня половина стика THROTTLE / CH3 формує brake 0.00→1.00, а серво гальма плавно йде min→max. Параметр center для гальма не використовується.</div>";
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

  h += "<div class='card'><h2>Налаштування / OTA</h2>";
  h += "<a href='/settings/export'><button type='button'>Експорт налаштувань</button></a> <a href='/logs' target='_blank'><button type='button'>Відкрити log.txt</button></a>";
  h += "<form id='otaForm' method='POST' action='/update' enctype='multipart/form-data' style='margin-top:8px'>";
  h += "<label for='fwFile' class='filebtn'>Виберіть .bin прошивки</label><span id='fwName' class='filename'>Файл не вибрано</span>";
  h += "<input id='fwFile' type='file' name='firmware' accept='.bin,application/octet-stream'><br><button id='otaBtn' type='submit'>Завантажити прошивку</button> <button id='espRebootBtn' type='button' class='danger' onclick='espReboot()'>Перезавантажити ESP</button>";
  h += "<div class='progress'><div id='otaBar' class='bar'>0%</div></div><div id='otaMsg' class='mono'></div></form>";
  h += "</div>";

  h += "<script>";
  h += "function q(id){return document.getElementById(id)}function txt(id,v,cls){let e=q(id);if(!e)return;e.textContent=v;if(cls!==undefined)e.className=cls}function val(id){let e=q(id);return e?e.value:''}function setv(id,v){let e=q(id);if(e)e.value=v}function n(v,d){v=Number(v);return isFinite(v)?v.toFixed(d):'--'}";
  h += "function crsfGearName(v){return Number(v)<0?'R':(Number(v)>0?'F':'N')}function crsfMapLabels(){let labels=[];let defs=[['steering_ch','Кермо'],['throttle_ch','Газ'],['brake_ch','Гальмо'],['gear_ch','F/N/R'],['arm_ch','ARM'],['stop_ch','CRSF/STOP'],['ignition_ch','Запалювання'],['starter_ch','Стартер'],['light_ch','Світло']];for(let k=0;k<defs.length;k++){let e=q(defs[k][0]);let ch=parseInt(e?e.value:0);if(ch>=1&&ch<=16){labels[ch-1]=(labels[ch-1]?labels[ch-1]+', ':'')+defs[k][1];}}return labels}";
  h += "function renderCrsfChannels(j){let info='CRSF '+(j.crsf?'OK':'NO')+' | source='+j.control_source+' | packets='+(j.packets||0)+' crc='+(j.crcFails||0)+' bad='+(j.badFrames||0)+' | RSSI '+j.uplink_rssi_1+'/'+j.uplink_rssi_2+' dBm LQ '+j.uplink_lq+'% SNR '+j.uplink_snr+' dB';info+='\\nПісля призначень: кермо='+n(j.crsf_steer,3)+' газ='+n(j.crsf_thr,3)+' гальмо='+n(j.crsf_brake,3)+' передача='+crsfGearName(j.crsf_gear)+' ARM='+(j.crsf_arm_cmd?'ON':'OFF')+' запалювання='+(j.crsf_ign_cmd?'ON':'OFF')+' світло='+(j.crsf_light_cmd?'ON':'OFF')+' стартер='+(j.crsf_starter_cmd?'ON':'OFF');txt('crsfMonInfo',info,j.crsf?'mono ok':'mono bad');let g=q('crsfMonGrid');if(!g)return;let arr=Array.isArray(j.ch)?j.ch:[];let labels=crsfMapLabels();let html='';for(let i=0;i<16;i++){let v=Number(arr[i]);let ok=isFinite(v)&&v>=800&&v<=2200;let vv=isFinite(v)?Math.round(v):0;let cls=ok?'crsfCell':'crsfCell bad';let tag=labels[i]?'<em>'+labels[i]+'</em>':'<em>&nbsp;</em>';html+='<div class=\"'+cls+'\"><b>CH'+(i+1)+'</b><span>'+vv+' мкс</span>'+tag+'</div>';}g.innerHTML=html}";
  h += "function updateCompanionUi(j){let active=!!j.companion_reboot_active;let left=Math.ceil((Number(j.companion_reboot_left_ms)||0)/1000);let line='COMPANION: GPIO'+j.companion_relay_pin+' relay='+(j.companion_relay_on?'P_ON PRESSED':'released')+' | state='+(j.companion_reboot_stage_name||'idle')+(active?' | left ~'+left+' s':'');txt('companionState',line,active?'mono ok':'mono');let b=q('companionRebootBtn');if(b){b.disabled=active;b.textContent=active?'Перезавантаження companion...':'Перезавантажити companion computer';}}";
  h += "async function companionReboot(){if(!confirm('Перезавантажити companion computer?\\nGPIO буде натиснуто 5 с, відпущено 3 с, потім натиснуто 1 с.'))return;try{let r=await fetch('/companion_reboot',{method:'POST',cache:'no-store'});let j=await r.json();txt('companionState',j.message||'COMPANION reboot started',j.ok?'mono ok':'mono bad');pollStatus();}catch(e){txt('companionState','COMPANION reboot ERR: '+e,'mono bad');}}";
  h += "async function espReboot(){if(!confirm('Перезавантажити ESP32-контролер?\\nКерування і WEB тимчасово зникнуть, потім сторінку треба оновити.'))return;let b=q('espRebootBtn');if(b){b.disabled=true;b.textContent='ESP перезавантажується...';}try{let r=await fetch('/esp_reboot',{method:'POST',cache:'no-store'});let t=await r.text();let m=q('otaMsg');if(m)m.textContent=t+'\\nЗачекайте 5-10 секунд і оновіть сторінку.';}catch(e){let m=q('otaMsg');if(m)m.textContent='ESP reboot request sent / connection closed: '+e;}}";
  h += "async function pollStatus(){try{let r=await fetch('/status',{cache:'no-store'});if(!r.ok)throw new Error('HTTP '+r.status);let j=await r.json();txt('batv',n(j.battery_v,2)+' V',j.battery_low?'bad':'ok');txt('batpct',n(j.battery_percent,0)+'%',j.battery_low?'bad':'ok');txt('batrelay','ON < '+n(j.battery_low_threshold,2)+' V, OFF > '+n(j.battery_low_release,2)+' V, реле LOW BAT1: '+j.low_battery_relay);txt('batcal','BAT1 raw: '+n(j.battery_raw_v,2)+' V, k: '+n(j.battery_cal_factor,5)+', ADC: '+n(j.battery_adc_v,3)+' V');txt('bat2v',n(j.battery2_v,2)+' V',j.battery2_low?'bad':'ok');txt('bat2pct',n(j.battery2_percent,0)+'%',j.battery2_low?'bad':'ok');txt('bat2relay','ON < '+n(j.battery2_low_threshold,2)+' V, OFF > '+n(j.battery2_low_release,2)+' V, реле LOW BAT2: '+j.low_battery2_relay);txt('bat2cal','BAT2 raw: '+n(j.battery2_raw_v,2)+' V, ADC: '+n(j.battery2_adc_v,3)+' V');txt('mpucal',' MPU '+(j.attitude_ok?'OK':'NO')+' raw P/R: '+n(j.mpu_raw_pitch,1)+' / '+n(j.mpu_raw_roll,1)+'°, offset P/R: '+n(j.mpu_pitch_offset,1)+' / '+n(j.mpu_roll_offset,1)+'°, out P/R: '+n(j.pitch_deg,1)+' / '+n(j.roll_deg,1)+'°');txt('compasscal','live: seen='+j.compass_seen+' ok='+j.compass_ok+' age='+j.compass_age_ms+'ms node='+j.compass_node+' sensor='+j.compass_sensor+' hdg='+n(j.compass_heading,1)+'° mag X/Y/Z='+n(j.mag_x,5)+'/'+n(j.mag_y,5)+'/'+n(j.mag_z,5)+'\\ncal: active='+j.compass_cal_active+' samples='+j.compass_cal_samples+' min/max X='+n(j.compass_min_x,4)+'/'+n(j.compass_max_x,4)+' Y='+n(j.compass_min_y,4)+'/'+n(j.compass_max_y,4)+' Z='+n(j.compass_min_z,4)+'/'+n(j.compass_max_z,4)+' off X/Y/Z='+n(j.compass_off_x,4)+'/'+n(j.compass_off_y,4)+'/'+n(j.compass_off_z,4)+' scale X/Y/Z='+n(j.compass_scale_x,3)+'/'+n(j.compass_scale_y,3)+'/'+n(j.compass_scale_z,3)+' hdgOff='+n(j.compass_heading_offset,1)+'° orient='+j.compass_orientation+' '+j.compass_orientation_name);let s='CRSF: '+(j.crsf?'OK':'NO')+' | source='+j.control_source+' | WEB alive='+j.web_control_alive+' | RemoteTX12='+j.remote_tx12_enabled+' | safe='+j.safe+'\\n';s+='GPS: valid='+j.gps_valid+' fix='+j.gps_fix+' type='+j.gps_fix_type+' SV='+j.gps_sv+' '+n(j.gps_lat,7)+','+n(j.gps_lon,7)+' speed='+n(j.gps_speed_kmh,2)+' age='+j.gps_age_ms+'ms\\n';s+='CAN compass: seen='+j.compass_seen+' ok='+j.compass_ok+' hdg='+n(j.compass_heading,1)+' | MPU: '+(j.attitude_ok?'OK':'NO')+' pitch='+n(j.pitch_deg,1)+' roll='+n(j.roll_deg,1);renderCrsfChannels(j);updateCompanionUi(j);txt('st',s);}catch(e){txt('st','STATUS ERR: '+e,'bad');}}";
  h += "function setReturnLine(j){let wait=Math.round((j.wait_left_ms||0)/1000);txt('returnModeAdv','RETURN: '+(j.enabled?'ON':'OFF')+' state='+(j.state||'--')+' pts='+(j.points||0)+' ready='+(j.ready?'yes':'no')+(wait>0?' wait='+wait+'s':'')+' spd='+n(j.cfg_target_speed,1)+' pulse='+n(j.cfg_pulse_period,1)+'s/'+n(j.cfg_pulse_duty,0)+'%',j.enabled?'mono ok':'mono bad');let on=q('returnBtnOnAdv'),off=q('returnBtnOffAdv');if(on)on.className=j.enabled?'ctlon':'';if(off)off.className=j.enabled?'danger':'ctlon'}async function pollReturnMode(){try{let r=await fetch('/auto_return_status',{cache:'no-store'});if(!r.ok)throw new Error('HTTP '+r.status);setReturnLine(await r.json())}catch(e){txt('returnModeAdv','RETURN ERR: '+e,'mono bad')}}async function setAutoReturn(en){try{await fetch('/auto_return_set?en='+(en?1:0),{cache:'no-store'});setTimeout(pollReturnMode,250)}catch(e){txt('returnModeAdv','RETURN SET ERR: '+e,'mono bad')}}";
  h += "async function loadAutoReturnConfig(){try{let r=await fetch('/auto_return_config',{cache:'no-store'});if(!r.ok)throw new Error('HTTP '+r.status);let j=await r.json();setv('arWait',j.wait_s);setv('arGps',j.gps_timeout_s);setv('arStep',j.breadcrumb_step_m);setv('arMinSpeed',j.min_record_speed_mps);setv('arMinPts',j.min_points);setv('arWpRad',j.wp_radius_m);setv('arTurnOk',j.turn_ok_deg);setv('arTurnAbort',j.turn_abort_m);setv('arTurnMax',j.turn_max_s);setv('arTurnPulse',j.turn_pulse_s);setv('arTurnThr',j.turn_throttle);setv('arFollowThr',j.follow_throttle);setv('arTargetSpeed',j.target_speed_kmh);setv('arPulsePeriod',j.pulse_period_s);setv('arPulseDuty',j.pulse_duty_pct);setv('arSteerFull',j.steer_full_error_deg);setv('arLineGain',j.line_gain_deg_per_m);setv('arRealDrive',j.real_drive?1:0);txt('arCfgMsg','AUTO RETURN config loaded: speed='+j.target_speed_kmh+' km/h, thr='+j.follow_throttle+', pulse='+j.pulse_period_s+'s/'+j.pulse_duty_pct+'%','mono ok')}catch(e){txt('arCfgMsg','AUTO RETURN config ERR: '+e,'mono bad')}}";
  h += "async function saveAutoReturnConfig(){let p=new URLSearchParams();p.set('wait_s',val('arWait'));p.set('gps_s',val('arGps'));p.set('step_m',val('arStep'));p.set('min_speed_mps',val('arMinSpeed'));p.set('min_pts',val('arMinPts'));p.set('wp_radius_m',val('arWpRad'));p.set('turn_ok_deg',val('arTurnOk'));p.set('turn_abort_m',val('arTurnAbort'));p.set('turn_max_s',val('arTurnMax'));p.set('turn_pulse_s',val('arTurnPulse'));p.set('turn_thr',val('arTurnThr'));p.set('follow_thr',val('arFollowThr'));p.set('target_speed',val('arTargetSpeed'));p.set('pulse_period',val('arPulsePeriod'));p.set('pulse_duty',val('arPulseDuty'));p.set('steer_full',val('arSteerFull'));p.set('line_gain',val('arLineGain'));p.set('real_drive',val('arRealDrive'));try{let r=await fetch('/auto_return_config',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:p});if(!r.ok)throw new Error('HTTP '+r.status);let j=await r.json();txt('arCfgMsg','AUTO RETURN config saved: speed='+j.target_speed_kmh+' km/h, thr='+j.follow_throttle+', pulse='+j.pulse_period_s+'s/'+j.pulse_duty_pct+'%','mono ok');pollReturnMode()}catch(e){txt('arCfgMsg','AUTO RETURN config SAVE ERR: '+e,'mono bad')}}";
  h += "let f=q('fwFile'),otaForm=q('otaForm'),otaBar=q('otaBar'),otaMsg=q('otaMsg'),otaBtn=q('otaBtn');";
  h += "if(f)f.addEventListener('change',()=>{txt('fwName',(f.files&&f.files[0])?f.files[0].name:'Файл не вибрано')});";
  h += "if(otaForm)otaForm.addEventListener('submit',(e)=>{e.preventDefault();if(!f||!f.files||!f.files.length){txt('otaMsg','Спочатку виберіть файл прошивки .bin','bad');return;}let fd=new FormData();fd.append('firmware',f.files[0]);let xhr=new XMLHttpRequest();if(otaBtn)otaBtn.disabled=true;txt('otaMsg','Завантаження: '+f.files[0].name,'mono');if(otaBar){otaBar.style.width='0%';otaBar.textContent='0%';}xhr.upload.onprogress=(ev)=>{if(ev.lengthComputable&&otaBar){let p=Math.round(ev.loaded*100/ev.total);otaBar.style.width=p+'%';otaBar.textContent=p+'%';}};xhr.onload=()=>{if(otaBar){otaBar.style.width='100%';otaBar.textContent='100%';}txt('otaMsg',xhr.responseText||'OTA завершено. Перезавантаження...','mono ok');};xhr.onerror=()=>{if(otaBtn)otaBtn.disabled=false;txt('otaMsg','Помилка OTA-завантаження','bad');};xhr.open('POST','/update',true);xhr.send(fd);});";
  h += "loadAutoReturnConfig();pollReturnMode();pollStatus();setInterval(pollReturnMode,1000);setInterval(pollStatus,500);";
  h += "</script></body></html>";
  return h;
}

String htmlPage(bool advanced) {
  if (advanced) return htmlAdvancedPage();
  String h;
  h.reserve(47000);

  h += "<!doctype html><html><head><meta charset='utf-8'>";
  h += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  h += "<title>QuadRC</title>";
  h += "<link rel='stylesheet' href='https://unpkg.com/leaflet@1.9.4/dist/leaflet.css'>";
  h += "<style>";
  h += ":root{--video-frame-w:";
  h += String(WEB_VIDEO_FRAME_W);
  h += "px;--video-frame-h:";
  h += String(WEB_VIDEO_FRAME_H);
  h += "px;}";
  h += "body{font-family:Arial,sans-serif;background:#111;color:#eee;margin:0;padding:14px}";
  h += "h1,h2{margin:10px 0}.card{background:#1d1d1d;border:1px solid #333;border-radius:12px;padding:12px;margin:10px 0}";
  h += ".mainPage .advOnly{display:none!important}.advPage .mainOnly{display:none!important}.topnav a{text-decoration:none}.topnav button{margin-right:8px}";
  h += "fieldset{border:1px solid #444;border-radius:10px;margin:8px 0;padding:10px}legend{color:#9fd}";
  h += "label{display:block;margin:7px 0}input,select,button{font-size:16px;padding:7px;border-radius:8px;border:1px solid #555;background:#222;color:#fff}";
  h += "input{width:110px}button{background:#274;border-color:#4a7;cursor:pointer}.danger{background:#722;border-color:#a44}";
  h += ".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(260px,1fr));gap:10px}";
  h += ".ok{color:#6f6}.bad{color:#f66}.mono{font-family:Consolas,monospace;white-space:pre-wrap}";
  h += ".steerDebug{font-size:12px;font-weight:normal;margin-left:10px;white-space:nowrap;vertical-align:baseline}.gauge{position:relative;height:42px;background:#2a2a2a;border:1px solid #555;border-radius:12px;margin-top:8px;overflow:hidden}";
  h += ".gauge:before{content:'';position:absolute;left:50%;top:0;bottom:0;border-left:2px solid #888}";
  h += ".zone{position:absolute;left:5%;right:5%;top:18px;border-top:2px solid #555}";
  h += ".ptr{position:absolute;top:5px;width:4px;height:32px;background:#eee;border-radius:3px;left:50%;transform:translateX(-50%);transition:left .12s linear}";
  h += ".target{position:absolute;top:12px;width:10px;height:18px;border:2px solid #9fd;border-radius:4px;left:50%;box-sizing:border-box;transform:translateX(-50%);transition:left .12s linear}";
  h += ".filebtn{display:inline-block;font-size:16px;padding:9px 12px;border-radius:8px;border:1px solid #4a7;background:#274;color:#fff;cursor:pointer;margin-right:8px}";
  h += "#fwFile{display:none}.filename{display:inline-block;margin:8px 0;color:#9fd}";
  h += ".progress{width:100%;height:24px;background:#292929;border:1px solid #555;border-radius:10px;overflow:hidden;margin-top:10px}";
  h += ".bar{height:100%;width:0%;background:#4a7;text-align:center;line-height:24px;color:#fff;transition:width .15s linear}";
  h += ".joywrap{display:flex;flex-wrap:wrap;gap:16px;align-items:center}.joy{width:240px;height:240px;border-radius:50%;background:#222;border:2px solid #555;position:relative;touch-action:none;user-select:none}.joy:before{content:'';position:absolute;left:50%;top:0;bottom:0;border-left:1px solid #555}.joy:after{content:'';position:absolute;top:50%;left:0;right:0;border-top:1px solid #555}.knob{width:54px;height:54px;border-radius:50%;background:#8fd;border:2px solid #cff;position:absolute;left:93px;top:93px;box-shadow:0 0 12px #8fd}.ctlbtn{min-width:84px;margin:4px}.ctlon{background:#286;border-color:#7fa}.ctloff{background:#333;border-color:#666}.ctlstop{background:#286;border-color:#7fa}.vslider{writing-mode:bt-lr;-webkit-appearance:slider-vertical;width:50px;height:210px}";
  h += ".camwrap{display:flex;flex-wrap:wrap;gap:16px;align-items:flex-start}.camview{position:relative;display:block;width:var(--video-frame-w);height:var(--video-frame-h);max-width:100%;background:#111;border:1px solid #555;border-radius:12px;overflow:hidden}.camimg,.camframe{position:absolute;inset:0;width:100%;height:100%;background:#111;border:0;border-radius:0;overflow:hidden;z-index:1}.mainCrosshair{position:absolute;z-index:24;left:50%;top:50%;width:100px;height:100px;transform:translate(-50%,-50%);color:#99ff99;filter:drop-shadow(0 0 7px rgba(0,0,0,.75));pointer-events:none}.mainCrosshair .ch{position:absolute;background:currentColor;border-radius:999px;box-shadow:0 0 10px currentColor}.mainCrosshair .dot{left:50%;top:50%;width:3px;height:3px;transform:translate(-50%,-50%)}.mainCrosshair .h{height:3px;top:50%;transform:translateY(-50%)}.mainCrosshair .v{width:3px;left:50%;transform:translateX(-50%)}.mainCrosshair .left{left:0;right:calc(50% + 30px)}.mainCrosshair .right{right:0;left:calc(50% + 30px)}.mainCrosshair .top{top:0;bottom:calc(50% + 30px)}.mainCrosshair .bottom{bottom:0;top:calc(50% + 30px)}.batOverlay{position:absolute;z-index:20;top:10px;right:12px;padding:0;font-size:18px;font-weight:bold;background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}.fuelOverlay{position:absolute;z-index:23;right:12px;bottom:12px;width:20%;min-width:118px;max-width:180px;height:22px;font-size:12px;font-weight:bold;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}.fuelText{position:absolute;left:0;right:0;top:0;text-align:center;line-height:1}.fuelBar{position:absolute;left:0;right:0;bottom:0;height:10px;border:1px solid currentColor;border-radius:3px;background:rgba(0,0,0,.45);overflow:hidden}.fuelFill{height:100%;width:0%;background:currentColor;opacity:.88;border-radius:2px}.linkOverlay{position:absolute;z-index:20;top:8px;left:10px;padding:0;font-size:14px;font-weight:bold;line-height:1.12;background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}.compassOverlay{position:absolute;z-index:21;left:0;right:0;top:8px;margin:auto;width:82%;max-width:560px;text-align:center;font-size:16px;font-weight:bold;background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85)}.compassHdg{font-size:18px;line-height:1.0;margin-bottom:6px}.compassTapeBox{position:relative;height:20px;overflow:hidden}.compassCenter{position:absolute;left:50%;top:2px;bottom:2px;width:2px;background:currentColor;opacity:.8}.linkOverlay,.batOverlay,.fuelOverlay,.rollOverlay,.pitchOverlay,.compassOverlay{pointer-events:none}.compassTape{position:relative;height:20px;font-size:12px;font-weight:bold;opacity:.9;white-space:nowrap}.compassMark{position:absolute;top:0;transform:translateX(-50%)}.compassTick{position:absolute;bottom:0;width:1px;height:4px;background:currentColor;opacity:.65;transform:translateX(-50%)}.compassTick.major{height:7px;width:2px;opacity:.85}.pitchOverlay{position:absolute;z-index:23;right:8px;top:50%;transform:translateY(-50%);width:30px;height:190px;background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85);overflow:hidden}.pitchTape{position:relative;width:100%;height:100%;font-size:12px;font-weight:bold}.pitchMark{position:absolute;right:15px;transform:translateY(-50%);white-space:nowrap}.pitchTick{position:absolute;right:0;width:9px;height:1px;background:currentColor;opacity:.65}.pitchTick.major{width:15px;height:2px;opacity:.85}.pitchCenter{position:absolute;right:0;top:50%;width:22px;height:2px;background:#e22}.rollOverlay{position:absolute;z-index:22;left:50%;bottom:23px;width:520px;height:58px;transform:translateX(-50%);background:transparent;border:0;text-shadow:0 2px 3px rgba(0,0,0,.95),0 0 6px rgba(0,0,0,.85);overflow:hidden}.rollSvg{width:100%;height:100%;overflow:visible}.rollText{font-size:14px;font-weight:bold;fill:currentColor}.rollLine{stroke:currentColor;stroke-width:1.5;opacity:.9}.rollLine.minor{stroke-width:1;opacity:.65}.rollPointer{fill:#d22;stroke:#d22}.camurl{width:100%;max-width:760px}.webgrid{display:grid;grid-template-columns:minmax(360px,var(--video-frame-w)) minmax(620px,1fr);gap:16px;align-items:start}.videoCol{min-width:0}.ctrlPanel{min-width:620px}.ctrlInner{display:flex;flex-wrap:nowrap;gap:16px;align-items:flex-start}.ctrlTop{margin:0 0 8px 0}.topReturn{display:inline-block;margin-left:12px}.ctrlStatus{display:none}.steerOdoRow{position:relative;display:block;margin:10px auto 0 auto;max-width:var(--video-frame-w);min-height:96px}.steerBlock{width:520px;max-width:520px;margin:0 auto;text-align:center}.steerBlock .gauge{text-align:left}.odoBlock{position:absolute;right:0;top:0;width:240px;margin-top:0;padding:8px 10px;border:1px solid #444;border-radius:10px;background:#202020;text-align:left;box-sizing:border-box}.odoBlock b{color:#9fd}.odoLine{font-family:Consolas,monospace;font-size:15px;line-height:1.35}.bankWrap{margin-top:-48px}.controlBank{display:flex;gap:10px;align-items:flex-start}.keyPanel{min-width:178px}.btncol{display:flex;flex-direction:column;gap:6px}.btncol button{margin:0;width:120px;min-width:120px}.btncol .ctlon{background:#286;border-color:#7fa}.btncol .ctloff{background:#333;border-color:#666}.wasd{display:grid;grid-template-columns:54px 54px 54px;gap:5px;justify-content:center;margin-top:0}.wasd button,.speedrow button{height:42px;font-size:18px;font-weight:bold;margin:0}.wasd .empty{visibility:hidden}.speedrow{display:flex;gap:6px;justify-content:center;margin-top:8px}.speedrow button{width:54px}.keyon{background:#286!important;border-color:#7fa!important}@media(max-width:1660px){.webgrid{grid-template-columns:1fr}.ctrlPanel{min-width:0}.ctrlInner{flex-wrap:wrap}.bankWrap{margin-top:0}.camimg,.camframe{height:300px}}@media(max-width:900px){.steerOdoRow{flex-direction:column;align-items:center}.steerBlock{flex:0 1 auto;width:100%}.odoBlock{width:100%;max-width:520px;margin-top:0}}@media(max-width:520px){.controlBank{justify-content:center}.btncol button{width:100%;min-width:0}}";
  h += ".mainMiniMapWrap{margin-top:10px;width:360px;max-width:100%;overflow:hidden}.mainMiniMap{width:360px;height:210px;box-sizing:border-box;background:#090909;border:1px solid #555;border-radius:10px;overflow:hidden}.mainMiniMap .leaflet-control-container{display:none}.mainMapHint{font-family:Consolas,monospace;font-size:12px;color:#aaa;margin-top:4px}@media(max-width:1660px){.mainMiniMapWrap{width:360px}.mainMiniMap{width:360px;height:210px}}@media(max-width:520px){.mainMiniMapWrap{width:280px}.mainMiniMap{width:280px;height:190px}}";
  h += "</style></head><body class='";
  h += (advanced ? "advPage" : "mainPage");
  h += "'>";

  h += "<div class='card topnav mainOnly compactTop'><a href='/map' target='_blank'><button type='button'>GPS-карта</button></a> <a href='/mp' target='_blank'><button type='button'>Mission Planner</button></a> <a href='/advanced_settings' target='_blank'><button type='button'>Додаткові налаштування</button></a> <span id='gpsLine' class='mono'>GPS: --</span> <span id='returnModeMain' class='mono topReturn'>RET: --</span></div>";
  // Main page: AUTO RETURN buttons removed. RETURN state is shown near the GPS line.
  // v11.56: root page must not carry the whole hidden advanced UI.
  // Keep only tiny hidden compatibility nodes for the existing main-page JS.
  h += "<div id='mainCompat' style='display:none' aria-hidden='true'>";
  h += "<span id='batv'></span><span id='batpct'></span><span id='batrelay'></span><span id='bat2v'></span><span id='bat2pct'></span><span id='bat2relay'></span><span id='bat2cal'></span><span id='fuelDebug'></span>";
  h += "<div id='batcal'></div><span id='mpucal'></span><div id='compasscal'></div><div id='st'></div>";
  h += "<form id='otaForm'><input id='fwFile' type='file'><span id='fwName'></span><button id='otaBtn' type='submit'></button><div id='otaBar'></div><div id='otaMsg'></div></form>";
  h += "</div>";

  h += "<div class='mainOnly'>";
  h += "<div class='card'>";
  h += "<div class='webgrid'>";
  h += "<div class='videoCol'>";
  h += "<div style='margin:0 0 6px 0'><button type='button' id='camStartWebrtc'>Стрім</button> <button type='button' id='camOpenGo2rtc'>Відкрити окремо</button> <button type='button' id='camStop'>Зупинити</button> <span id='camState' class='mono'></span></div>";
  h += "<div class='camview'><div id='linkOverlay' class='linkOverlay ok'>GPS --<br>RSSI1 --<br>RSSI2 --<br>LQ --<br>SNR --</div><div id='batOverlay' class='batOverlay ok'>--.-- V&nbsp;&nbsp;--%</div><div id='fuelOverlay' class='fuelOverlay bad'><div id='fuelText' class='fuelText'>FUEL 0%</div><div class='fuelBar'><div id='fuelFill' class='fuelFill'></div></div></div><div id='rollOverlay' class='rollOverlay bad'><svg id='rollSvg' class='rollSvg' viewBox='0 0 520 58'></svg></div><div id='pitchOverlay' class='pitchOverlay bad'><div id='pitchTape' class='pitchTape'></div><div class='pitchCenter'></div></div><div id='compassOverlay' class='compassOverlay ok'><div id='compassHdg' class='compassHdg'>HDG ---°</div><div class='compassTapeBox'><div id='compassTape' class='compassTape'></div><div class='compassCenter'></div></div></div><div id='mainCrosshair' class='mainCrosshair'><div class='ch h left'></div><div class='ch h right'></div><div class='ch v top'></div><div class='ch v bottom'></div><div class='ch dot'></div></div><iframe id='camFrame' class='camframe' style='display:none;overflow:hidden' scrolling='no' allow='autoplay; fullscreen' referrerpolicy='no-referrer'></iframe></div>";
  h += "<div class='steerOdoRow'><div class='steerBlock'><b>Положення керма</b><span id='steerDebug' class='mono steerDebug'>RAW ADC: ---- | рух: STOP</span><div class='gauge'><div class='zone'></div><div id='steerTarget' class='target'></div><div id='steerPtr' class='ptr'></div></div></div><div class='odoBlock'><b>Одометр</b><div class='odoLine'>Всього: <span id='odoTotal'>--</span> м</div><div class='odoLine'>Сесія: <span id='odoSession'>--</span> м</div><div class='odoLine'>Датчик: <span id='odoSpeed'>--</span> км/год</div></div></div>";
  h += "</div>";
  h += "<div class='ctrlPanel'>";
  h += "<div class='ctrlTop'><button type='button' id='webEnable' class='ctlbtn ctloff'>WEB OFF</button> <button type='button' id='remoteTx12' class='ctlbtn ctloff'>Remote TX12 OFF</button></div>";
  h += "<div class='ctrlInner'>";
  h += "<div><div id='joy' class='joy'><div id='knob' class='knob'></div></div></div>";
  h += "<div class='bankWrap'><div class='controlBank'>";
  h += "<div class='btncol'>";
  h += "<button type='button' id='webStop' class='ctlbtn ctlstop'>CRSF</button>";
  h += "<button type='button' id='webArm' class='ctloff'>ARM</button>";
  h += "<button type='button' id='webIgn' class='ctloff'>Запалювання</button>";
  h += "<button type='button' id='gearF'>F</button>";
  h += "<button type='button' id='gearN' class='ctlon'>N</button>";
  h += "<button type='button' id='gearR'>R</button>";
  h += "<button type='button' id='webLight' class='ctloff'>Світло</button>";
  h += "<button type='button' id='webStarter' class='ctloff'>Стартер</button>";
  h += "</div>";
  h += "<div class='keyPanel'><div class='wasd'><span class='empty'></span><button type='button' id='keyW'>W</button><span class='empty'></span><button type='button' id='keyA'>A</button><button type='button' id='keyS'>S</button><button type='button' id='keyD'>D</button></div>";
  h += "<div class='speedrow'><button type='button' id='spd1'>1</button><button type='button' id='spd2'>2</button><button type='button' id='spd3'>3</button></div>";
  h += "<div id='keyVals' class='mono'>speed: 2 (60%)</div></div>";
  h += "</div><div id='webVals' class='mono' style='margin-top:8px'>thr=0 brake force=0 steer=0 gear=N</div></div>";
  h += "</div>";
  h += "<div id='mainMiniMapWrap' class='mainMiniMapWrap'><div id='mainMiniMap' class='mainMiniMap'><div class='mainMapHint' style='padding:8px'>Карта завантажується...</div></div></div>";
  h += "<div id='webState' class='mono ctrlStatus'>WEB: --</div>";
  h += "</div>";
  h += "</div></div>";
  h += "</div>";

  h += "<script>";
  h += "const ADV_PAGE=";
  h += (advanced ? "true" : "false");
  h += ";";
  h += "function fmtOdoMeters(km){let m=Math.max(0,Math.round((Number(km)||0)*1000));return String(m).replace(/\\B(?=(\\d{3})+(?!\\d))/g,' ');}";
  h += "const compassDirs=['N','NE','E','SE','S','SW','W','NW'];function angDiff(a,b){let d=((a-b+540)%360)-180;return d;}function updateCompassTape(hdg,ok){let tape=document.getElementById('compassTape');if(!tape)return;if(!ok){tape.innerHTML='<span class=\\'compassMark\\' style=\\'left:50%\\'>---</span>';return;}let w=tape.parentElement?tape.parentElement.clientWidth:400;let pxPerDeg=w/90;let html='';for(let a=-360;a<=720;a+=5){let d=angDiff(a,hdg);if(Math.abs(d)<=100){let left=50+(d*pxPerDeg*100/w);let major=((Math.round(a)%45+45)%45)==0;html+='<span class=\\'compassTick '+(major?'major':'')+'\\' style=\\'left:'+left.toFixed(2)+'%\\'></span>';}}for(let cycle=-1;cycle<=1;cycle++){for(let i=0;i<8;i++){let a=i*45+cycle*360;let d=angDiff(a,hdg);if(Math.abs(d)<=100){let left=50+(d*pxPerDeg*100/w);html+='<span class=\\'compassMark\\' style=\\'left:'+left.toFixed(2)+'%\\'>'+compassDirs[i]+'</span>';}}}tape.innerHTML=html;}function updatePitchTape(pitch,ok){let box=document.getElementById('pitchOverlay');let tape=document.getElementById('pitchTape');if(!box||!tape)return;box.className='pitchOverlay '+(ok?'ok':'bad');if(!ok){tape.innerHTML='';return;}let h=tape.clientHeight||210;let pxPerDeg=h/40;let html='';for(let a=-90;a<=90;a+=5){let d=a-pitch;if(Math.abs(d)<=30){let top=50-(d*pxPerDeg*100/h);let major=(Math.round(a)%10)==0;html+='<span class=\\'pitchTick '+(major?'major':'')+'\\' style=\\'top:'+top.toFixed(2)+'%\\'></span>';if(major){html+='<span class=\\'pitchMark\\' style=\\'top:'+top.toFixed(2)+'%\\'>'+a+'</span>';}}}tape.innerHTML=html;}function updateRollOverlay(roll,ok){let ro=document.getElementById('rollOverlay');let svg=document.getElementById('rollSvg');if(!ro||!svg)return;ro.className='rollOverlay '+(ok?'ok':'bad');if(!ok){svg.innerHTML='';return;}let cx=260,cy=275,r=255;let html='<path d=\\'M '+(cx-r)+' '+cy+' A '+r+' '+r+' 0 0 1 '+(cx+r)+' '+cy+'\\' class=\\'rollLine minor\\' fill=\\'none\\'/>';for(let a=-60;a<=60;a+=5){let d=a-roll;if(Math.abs(d)<=70){let rad=d*Math.PI/180;let x1=cx+r*Math.sin(rad);let y1=cy-r*Math.cos(rad);let len=(a%10==0)?11:6;let x2=cx+(r-len)*Math.sin(rad);let y2=cy-(r-len)*Math.cos(rad);let cls=(a%10==0)?'rollLine':'rollLine minor';html+='<line x1=\\''+x1.toFixed(1)+'\\' y1=\\''+y1.toFixed(1)+'\\' x2=\\''+x2.toFixed(1)+'\\' y2=\\''+y2.toFixed(1)+'\\' class=\\''+cls+'\\'/>';if(a%10==0){let xt=cx+(r-24)*Math.sin(rad);let yt=cy-(r-24)*Math.cos(rad)+4;html+='<text x=\\''+xt.toFixed(1)+'\\' y=\\''+yt.toFixed(1)+'\\' text-anchor=\\'middle\\' class=\\'rollText\\'>'+Math.abs(a)+'</text>';}}}html+='<polygon points=\\''+cx+',18 '+(cx-7)+',30 '+(cx+7)+',30\\' class=\\'rollPointer\\'/>';svg.innerHTML=html;}";
  h += "let mainMap=null,mainRover=null,mainTrack=null,mainMapCentered=false;";
  h += "function fitMainMiniMapToLayout(){let mapEl=document.getElementById(\'mainMiniMap\');let wrap=document.getElementById(\'mainMiniMapWrap\');let cam=document.querySelector(\'.videoCol .camview\');let panel=document.querySelector(\'.ctrlPanel\');let crsf=document.getElementById(\'webStop\');if(mapEl&&wrap&&panel&&crsf){let pr=panel.getBoundingClientRect();let rr=crsf.getBoundingClientRect();let w=Math.round(rr.right-pr.left);if(w>220&&w<520){wrap.style.width=w+\'px\';mapEl.style.width=w+\'px\';}}if(mapEl&&cam){let mb=mapEl.getBoundingClientRect();let cb=cam.getBoundingClientRect();let h=Math.round(cb.bottom-mb.top);if(h>160&&h<520){mapEl.style.height=h+\'px\';}}if(mainMap)setTimeout(()=>mainMap.invalidateSize(),30);}";
  h += "function initMainMiniMap(){let box=document.getElementById(\'mainMiniMap\');if(!box||typeof L===\'undefined\')return;mainMap=L.map(\'mainMiniMap\',{zoomControl:false,attributionControl:false,dragging:false,scrollWheelZoom:false,doubleClickZoom:false,boxZoom:false,keyboard:false,tap:false}).setView([48.45,35.05],18);L.tileLayer(\'https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/{z}/{y}/{x}\',{maxZoom:20}).addTo(mainMap);L.tileLayer(\'https://services.arcgisonline.com/ArcGIS/rest/services/Reference/World_Boundaries_and_Places/MapServer/tile/{z}/{y}/{x}\',{maxZoom:20}).addTo(mainMap);L.tileLayer(\'https://services.arcgisonline.com/ArcGIS/rest/services/Reference/World_Transportation/MapServer/tile/{z}/{y}/{x}\',{maxZoom:20}).addTo(mainMap);mainRover=L.circleMarker([48.45,35.05],{radius:7,weight:2,fillOpacity:.9}).addTo(mainMap);mainTrack=L.polyline([],{weight:3,opacity:.75}).addTo(mainMap);fitMainMiniMapToLayout();setTimeout(()=>{fitMainMiniMapToLayout();if(mainMap)mainMap.invalidateSize();},250);}";
  h += "function setupMainMiniMap(){let box=document.getElementById(\'mainMiniMap\');if(!box)return;if(typeof L===\'undefined\'){let sc=document.createElement(\'script\');sc.src=\'https://unpkg.com/leaflet@1.9.4/dist/leaflet.js\';sc.onload=initMainMiniMap;sc.onerror=()=>{box.innerHTML=\'<div class=\\\"mainMapHint\\\" style=\\\"padding:8px\\\">Leaflet не завантажено</div>\';};document.head.appendChild(sc);return;}initMainMiniMap();}";
  h += "function updateMainMiniMap(j){if(!mainMap||!mainRover)return;let lat=Number(j.gps_lat)||0,lon=Number(j.gps_lon)||0;if(Math.abs(lat)<0.0001&&Math.abs(lon)<0.0001)return;let p=[lat,lon];mainRover.setLatLng(p);if(mainTrack)mainTrack.addLatLng(p);if(!mainMapCentered){mainMap.setView(p,18);mainMapCentered=true;}else if(j.gps_fix){mainMap.panTo(p,{animate:false});}}";
  h += "function steerDriveText(j){let d=Number(j.steer_drive_dir)||0;let duty=Number(j.steer_drive_duty)||0;if(d>0)return 'рух: RPWM → duty '+duty;if(d<0)return 'рух: LPWM ← duty '+duty;return 'рух: STOP';}";
  h += "function setGaugeMarker(id,pct){let el=document.getElementById(id);if(!el)return;let g=el.parentElement;if(!g)return;let w=g.clientWidth||0,ew=el.offsetWidth||0;if(w<=0){el.style.left=Math.max(0,Math.min(100,pct))+'%';return;}let x=w*Math.max(0,Math.min(100,pct))/100;let half=ew/2;x=Math.max(half,Math.min(w-half,x));el.style.left=x+'px';}";
  h += "function xB2Icon(){return `<svg viewBox='0 8.8 32 14.2' aria-hidden='true' style='display:inline-block;width:1.65em;height:0.74em;vertical-align:-0.02em;margin:0 0.18em 0 0.04em'><path d='M31.937 9.287c-0.011 0-0.016-0.005-0.020-0.005-0.011 0-0.021 0.005-0.032 0.011-20.172 2.031-29.651 10.801-31.885 12.959l0.297 0.468h3.525c9.161-9.213 21.541-12.271 28.089-13.276l0.005 0.005c0.004 0 0.009-0.011 0.015-0.011 0.037-0.005 0.068-0.036 0.068-0.077 0-0.037-0.027-0.063-0.063-0.073zM0.505 14.011l-0.213 0.401 4.328 3.156c0.875-0.511 1.771-0.984 2.683-1.432l-2.901-2.125zM10.125 18.197c-0.719 0.532-1.448 1.095-2.235 1.756l3.803 2.765h3.943l0.167-0.359z' fill='currentColor'/></svg>`;}function batteryOverlayHtml(j){let b1=`<span class='${j.battery_low?'bad':'ok'}'>B1 ${j.battery_v.toFixed(2)} V ${j.battery_percent.toFixed(0)}%</span>`;let b2=`<span class='${j.battery2_low?'bad':'ok'}'>${xB2Icon()}B2: ${j.battery2_v.toFixed(2)} V ${j.battery2_percent.toFixed(0)}%</span>`;return b1+`<span style='opacity:.78;margin:0 .18em'> | </span>`+b2;}function updateFuelOverlay(j){let fo=document.getElementById('fuelOverlay'),ff=document.getElementById('fuelFill'),ft=document.getElementById('fuelText');if(!fo||!ff||!ft)return;let diag=String(j.fuel_diag||'ADS_OFF');let sensorOk=!!j.fuel_sensor_ok;let pct=sensorOk?Math.max(0,Math.min(100,Number(j.fuel_percent)||0)):0;ff.style.width=pct.toFixed(0)+'%';let label='FUEL ';if(diag==='ADS_OFF')label='збій датчика ';else if(diag==='SENSOR_OPEN')label='обрив датчика ';else if(diag==='SENSOR_SHORT')label='КЗ на корпус ';ft.textContent=label+pct.toFixed(0)+'%';fo.className='fuelOverlay '+(!sensorOk||pct<15?'bad':(pct<30?'warn':'ok'));}";
  h += "async function upd(){try{let r=await fetch('/status',{cache:'no-store'});if(!r.ok)throw new Error('status HTTP '+r.status);let j=await r.json();";
  h += "let bat=document.getElementById('batv');let bp=document.getElementById('batpct');let bat2=document.getElementById('bat2v');let bp2=document.getElementById('bat2pct');let bo=document.getElementById('batOverlay');let lo=document.getElementById('linkOverlay');if(bat){bat.textContent=j.battery_v.toFixed(2)+' V';bat.className=j.battery_low?'bad':'ok';}if(bp){bp.textContent=j.battery_percent.toFixed(0)+'%';bp.className=j.battery_low?'bad':'ok';}if(bat2){bat2.innerHTML=xB2Icon()+'B2: '+j.battery2_v.toFixed(2)+' V';bat2.className=j.battery2_low?'bad':'ok';}if(bp2){bp2.textContent=' '+j.battery2_percent.toFixed(0)+'%';bp2.className=j.battery2_low?'bad':'ok';}if(bo){bo.innerHTML=batteryOverlayHtml(j);bo.className='batOverlay';}updateFuelOverlay(j);if(lo){if(j.link_stats_fresh){let gpsTxt=(j.gps_fix?'GPS FIX':'GPS NO FIX');lo.innerHTML=gpsTxt+'<br>RSSI1 -'+j.uplink_rssi_1+' dBm<br>RSSI2 -'+j.uplink_rssi_2+' dBm<br><span '+(j.uplink_lq<50?'class=bad':'')+'>LQ '+j.uplink_lq+'%</span><br>SNR '+j.uplink_snr+' dB';lo.className='linkOverlay '+((j.link_stats_fresh&&(Number(j.uplink_lq)||0)>=50)?'ok':'bad');}else{let gpsTxt=(j.gps_fix?'GPS FIX':'GPS NO FIX');lo.innerHTML=gpsTxt+'<br>RSSI1 --<br>RSSI2 --<br>LQ --<br>SNR --';lo.className='linkOverlay '+((j.link_stats_fresh&&(Number(j.uplink_lq)||0)>=50)?'ok':'bad');}}let co=document.getElementById('compassOverlay');let ch=document.getElementById('compassHdg');if(co&&ch){if(j.compass_seen){ch.textContent='HDG '+j.compass_heading.toFixed(0)+'°';co.className='compassOverlay '+(j.compass_ok?'ok':'bad');updateCompassTape(j.compass_heading,true);}else{ch.textContent='HDG ---°';co.className='compassOverlay bad';updateCompassTape(0,false);}}updatePitchTape(j.pitch_deg,j.attitude_ok);updateRollOverlay(j.roll_deg,j.attitude_ok);document.getElementById('batrelay').textContent='ON < '+j.battery_low_threshold.toFixed(2)+' V, OFF > '+j.battery_low_release.toFixed(2)+' V, реле LOW BAT1: '+j.low_battery_relay;let b2r=document.getElementById('bat2relay');if(b2r)b2r.textContent=' LOW BAT2: '+j.low_battery2_relay;document.getElementById('batcal').textContent='BAT1 raw: '+j.battery_raw_v.toFixed(2)+' V, k: '+j.battery_cal_factor.toFixed(5)+', ADC: '+j.battery_adc_v.toFixed(3)+' V';let b2c=document.getElementById('bat2cal');if(b2c)b2c.textContent=' BAT2 raw: '+j.battery2_raw_v.toFixed(2)+' V, ADC: '+j.battery2_adc_v.toFixed(3)+' V';let fuelDbg=document.getElementById('fuelDebug');if(fuelDbg)fuelDbg.textContent=' Fuel ADS1015: '+(j.fuel_ads_ok?'OK':'NO')+' pct='+Number(j.fuel_percent||0).toFixed(1)+' raw='+Number(j.fuel_percent_raw||0).toFixed(1)+' R='+Number(j.fuel_sender_ohm||0).toFixed(1)+'Ω V='+Number(j.fuel_voltage||0).toFixed(4)+' rawADC='+j.fuel_ads_raw+' good/bad='+j.fuel_good+'/'+j.fuel_bad;let mc=document.getElementById('mpucal');if(mc){mc.textContent=' MPU '+(j.attitude_ok?'OK':'NO')+' raw P/R: '+j.mpu_raw_pitch.toFixed(1)+' / '+j.mpu_raw_roll.toFixed(1)+'°, offset P/R: '+j.mpu_pitch_offset.toFixed(1)+' / '+j.mpu_roll_offset.toFixed(1)+'°, out P/R: '+j.pitch_deg.toFixed(1)+' / '+j.roll_deg.toFixed(1)+'°';}let cc=document.getElementById('compasscal');if(cc){cc.textContent='live: seen='+j.compass_seen+' ok='+j.compass_ok+' age='+j.compass_age_ms+'ms node='+j.compass_node+' sensor='+j.compass_sensor+' hdg='+j.compass_heading.toFixed(1)+'° mag X/Y/Z='+j.mag_x.toFixed(5)+'/'+j.mag_y.toFixed(5)+'/'+j.mag_z.toFixed(5)+'\\ncal: active='+j.compass_cal_active+' samples='+j.compass_cal_samples+' min/max X='+j.compass_min_x.toFixed(4)+'/'+j.compass_max_x.toFixed(4)+' Y='+j.compass_min_y.toFixed(4)+'/'+j.compass_max_y.toFixed(4)+' Z='+j.compass_min_z.toFixed(4)+'/'+j.compass_max_z.toFixed(4)+' off X/Y/Z='+j.compass_off_x.toFixed(4)+'/'+j.compass_off_y.toFixed(4)+'/'+j.compass_off_z.toFixed(4)+' scale X/Y/Z='+j.compass_scale_x.toFixed(3)+'/'+j.compass_scale_y.toFixed(3)+'/'+j.compass_scale_z.toFixed(3)+' hdgOff='+j.compass_heading_offset.toFixed(1)+'° orient='+j.compass_orientation+' '+j.compass_orientation_name;}let gl=document.getElementById('gpsLine');if(gl){gl.textContent='GPS: '+(j.gps_valid?'valid':'no data')+' fix='+j.gps_fix+' type='+j.gps_fix_type+' SV='+j.gps_sv+' '+j.gps_lat.toFixed(7)+','+j.gps_lon.toFixed(7)+' '+j.gps_speed_kmh.toFixed(2)+' km/h age='+j.gps_age_ms+'ms';}let ot=document.getElementById('odoTotal');if(ot)ot.textContent=fmtOdoMeters(j.odo_total_km);let os=document.getElementById('odoSession');if(os)os.textContent=fmtOdoMeters(j.odo_session_km);let osp=document.getElementById('odoSpeed');if(osp)osp.textContent=(Number(j.speed_kmh)||0).toFixed(2);let sd=document.getElementById('steerDebug');if(sd){sd.textContent='RAW ADC: '+j.steer_adc+' | '+steerDriveText(j);sd.className='mono steerDebug '+((Number(j.steer_drive_dir)||0)?'warn':'ok');}updateMainMiniMap(j);fitMainMiniMapToLayout();remoteTx12=!!j.remote_tx12_enabled;let src=String(j.control_source||'CRSF');let mirrorExternal=false;if(remoteTx12&&src==='TX12'){uiSource='TX12';web.en=false;webLastSentEnabled=false;web.arm=!!j.armed;web.stop=!!j.stop;web.ign=!!j.relay_ignition;web.light=!!j.relay_light;web.starter=!!j.relay_starter;web.steer=Number(j.web_steer)||0;web.thr=Number(j.web_thr)||0;web.brake=Number(j.web_brake)||0;web.gear=Number(j.web_gear)||0;mirrorExternal=true;}else if(!web.en&&src==='CRSF'){uiSource='CRSF';web.arm=!!j.armed;web.stop=!!j.stop;web.ign=!!j.relay_ignition;web.light=!!j.relay_light;web.starter=!!j.relay_starter;web.steer=Number(j.crsf_steer)||0;web.thr=Number(j.crsf_thr)||0;web.brake=Number(j.crsf_brake)||0;web.gear=Number(j.crsf_gear)||0;mirrorExternal=true;}else{uiSource=web.en?'WEB':src;}if(Object.prototype.hasOwnProperty.call(j,'return_enabled')){let rw=Math.round((Number(j.return_wait_left_ms)||0)/1000);returnLine='RET '+(j.return_enabled?'ON':'OFF')+' '+(j.return_state||'--')+' p'+(j.return_points||0)+' '+(j.return_ready?'ready':'no')+(rw>0?' w'+rw+'s':'');}if(mirrorExternal){keyState.w=false;keyState.a=false;keyState.s=false;keyState.d=false;let tv=(Number(j.steer_target_pct)||50);let visualSteer=Math.max(-1,Math.min(1,(tv-50)/50));joyShowVisual(visualSteer,web.thr,web.brake);}else if(web.en){joyShowCmd(web.steer,web.thr,web.brake);}updWebUi();lastWebAlive=!!j.web_control_alive;lastWebAge=Number(j.web_control_age_ms)||0;lastCrsfOk=!!j.crsf;let ws=document.getElementById('webState');if(ws&&!web.en){updateWebStateText();}";
  h += "let s='CRSF: '+(j.crsf?'OK':'NO')+'\\nARM: '+j.armed+'   STOP: '+j.stop+'   SAFE: '+j.safe+'\\n';";
  h += "s+='CTRL: source='+j.control_source+' WEB='+j.web_control_enabled+' alive='+j.web_control_alive+' RemoteTX12='+j.remote_tx12_enabled+' age='+j.web_control_age_ms+'ms\\n';";
  h += "s+='WDT: '+j.wdt_timeout_ms+' ms   HB: '+j.heartbeat_timeout_ms+' ms   RTC boots/HB resets: '+j.rtc_boot_counter+'/'+j.rtc_hb_reboots+'\\n';";
  h += "s+='channel FS: '+j.channel_fs+'   trip CH: '+j.channel_fs_trip_ch+'   value: '+j.channel_fs_trip_val+'\\n';";
  h += "s+='CAN: started='+j.can_started+' instErr='+j.can_install_err+' startErr='+j.can_start_err+' upd='+j.can_update_calls+' state='+j.can_bus_state+' qrx='+j.can_msgs_to_rx+' qtx='+j.can_msgs_to_tx+' rx='+j.can_rx+' tx='+j.can_tx+' txFail='+j.can_tx_failed+' rxMiss='+j.can_rx_missed+' busErr='+j.can_bus_error+' alloc='+j.can_alloc_req+'/'+j.can_alloc_resp+' aB='+j.can_alloc_req_b0+'/'+j.can_alloc_req_b1+'>'+j.can_alloc_resp_b0+'/'+j.can_alloc_resp_b1+' uid='+j.can_alloc_uid_len+' pay='+j.can_alloc_payload_len+' reqN='+j.can_alloc_requested_node+' stg='+j.can_alloc_stage+' badStg='+j.can_alloc_stage_mismatch+' tout='+j.can_alloc_timeout_resets+' mf='+j.can_alloc_multi_frames+' mag='+j.can_mag_frames+' lastType='+j.can_last_type+' src='+j.can_last_src+' dlc='+j.can_last_dlc+' rxAge='+j.can_last_rx_age+'ms txAge='+j.can_last_tx_age+'ms compass='+j.compass_ok+' hdg='+j.compass_heading.toFixed(1)+'\\n';";
  h += "s+='MPU6050: '+(j.attitude_ok?'OK':'NO')+' good/bad='+j.mpu_good+'/'+j.mpu_bad+' pitch='+j.pitch_deg.toFixed(1)+' roll='+j.roll_deg.toFixed(1)+' raw='+j.mpu_raw_pitch.toFixed(1)+'/'+j.mpu_raw_roll.toFixed(1)+' off='+j.mpu_pitch_offset.toFixed(1)+'/'+j.mpu_roll_offset.toFixed(1)+' ax/ay/az='+j.mpu_ax.toFixed(3)+'/'+j.mpu_ay.toFixed(3)+'/'+j.mpu_az.toFixed(3)+'\\n';";
  h += "s+='GPS: valid='+j.gps_valid+' fix='+j.gps_fix+' type='+j.gps_fix_type+' SV='+j.gps_sv+' lat/lon='+j.gps_lat.toFixed(7)+'/'+j.gps_lon.toFixed(7)+' speed='+j.gps_speed_kmh.toFixed(2)+' age='+j.gps_age_ms+'ms pvt='+j.gps_good_pvt+'\\n';";
  h += "s+='steer ADC: '+j.steer_adc+' target: '+j.steer_target+' driveDir: '+j.steer_drive_dir+' duty: '+j.steer_drive_duty+'\\n';";
  h += "s+='BRAKE proportional: force='+j.brake_cmd01.toFixed(3)+' servo='+j.servo_brake_us+' us webBrake='+j.web_brake.toFixed(3)+' crsfBrake='+j.crsf_brake.toFixed(3)+' CH3='+j.crsf_ch3_us+' signed='+j.crsf_ch3_signed.toFixed(3)+'\\n';";
  h += "s+='FUEL: '+j.fuel_diag+' pct='+j.fuel_percent.toFixed(1)+' raw='+j.fuel_percent_raw.toFixed(1)+' A0='+j.fuel_voltage.toFixed(4)+'V R='+j.fuel_sender_ohm.toFixed(1)+'Ω ADSraw='+j.fuel_ads_raw+' good/bad='+j.fuel_good+'/'+j.fuel_bad+' age='+j.fuel_age_ms+'ms\\n';";
  h += "s+='реле запалювання: '+j.relay_ignition+'   стартер: '+j.relay_starter+'   світло: '+j.relay_light+'\\n';";
  h += "s+='RMT servo OK T/B/G: '+j.servo_rmt_ok_throttle+'/'+j.servo_rmt_ok_brake+'/'+j.servo_rmt_ok_gear+'\\n';";
  h += "s+='RMT BTS OK R/L: '+j.bts_rmt_ok_rpwm+'/'+j.bts_rmt_ok_lpwm+'\\n';";
  h += "s+='speed: '+j.speed_kmh.toFixed(2)+' km/h, '+j.speed_hz.toFixed(2)+' Hz\\n';";
  h += "s+='packets: '+j.packets+' crcFails: '+j.crcFails+' badFrames: '+j.badFrames+'\\n';s+='servo gas: '+j.servo_throttle_us+' us   servo brake: '+j.servo_brake_us+' us   servo gear: '+j.servo_gear_us+' us\\n';s+='cmd gas: '+j.throttle_cmd01.toFixed(3)+'   cmd brake: '+j.brake_cmd01.toFixed(3)+'   mode gas/brake/gear: '+j.throttle_mode+'/'+j.brake_mode+'/'+j.gear_mode+'\\n\\n';";
  h += "for(let i=0;i<16;i++){s+='CH'+(i+1)+': '+j.ch[i]+' us\\n';}";
  h += "document.getElementById('st').textContent=s;let p=Math.max(0,Math.min(100,j.steer_pct));let t=Math.max(0,Math.min(100,j.steer_target_pct));setGaugeMarker('steerPtr',p);setGaugeMarker('steerTarget',t);}catch(e){let st=document.getElementById('st');if(st)st.textContent='STATUS ERR: '+e;let bat=document.getElementById('batv');let bp=document.getElementById('batpct');if(bat)bat.textContent='STATUS ERR';if(bp)bp.textContent='';}}";
  h += "let fw=document.getElementById('fwFile');let fwName=document.getElementById('fwName');let otaForm=document.getElementById('otaForm');let otaBar=document.getElementById('otaBar');let otaMsg=document.getElementById('otaMsg');let otaBtn=document.getElementById('otaBtn');fw.addEventListener('change',()=>{fwName.textContent=fw.files.length?fw.files[0].name:'Файл не вибрано';});otaForm.addEventListener('submit',(e)=>{e.preventDefault();if(!fw.files.length){otaMsg.textContent='Спочатку виберіть файл прошивки .bin';return;}let fd=new FormData();fd.append('firmware',fw.files[0]);let xhr=new XMLHttpRequest();otaBtn.disabled=true;otaMsg.textContent='Завантаження: '+fw.files[0].name;otaBar.style.width='0%';otaBar.textContent='0%';xhr.upload.onprogress=(ev)=>{if(ev.lengthComputable){let p=Math.round(ev.loaded*100/ev.total);otaBar.style.width=p+'%';otaBar.textContent=p+'%';}};xhr.onload=()=>{otaBar.style.width='100%';otaBar.textContent='100%';otaMsg.textContent=xhr.responseText||'OTA завершено. Перезавантаження...';};xhr.onerror=()=>{otaBtn.disabled=false;otaMsg.textContent='Помилка OTA-завантаження';};xhr.open('POST','/update',true);xhr.send(fd);});";
  h += "let web={en:false,arm:false,stop:false,ign:false,starter:false,light:false,gear:0,steer:0,thr:0,brake:0};let remoteTx12=false;let uiSource='WEB';let returnLine='RETURN: --';let lastWebAlive=false;let lastWebAge=0;let lastCrsfOk=false;function updateWebStateText(){let ws=document.getElementById('webState');if(ws&&!web.en){let srcAge='';if(uiSource==='CRSF'){srcAge=(lastCrsfOk?'OK':'LOST');}else if(uiSource==='TX12'){srcAge=(lastWebAlive?'OK':'LOST')+' '+lastWebAge+'ms';}else if(uiSource==='WEB'){srcAge=(lastWebAlive?'OK':'LOST')+' '+lastWebAge+'ms';}else{srcAge=uiSource;}ws.textContent='SRC '+uiSource+' '+srcAge+' | REM '+(remoteTx12?'ON':'OFF')+'\\n'+returnLine;}}let webLastSentEnabled=false;let keyState={w:false,a:false,s:false,d:false};let speedLevel=2;let speedVals=[0,0.30,0.60,1.00];let joy=document.getElementById('joy'),knob=document.getElementById('knob');let dragging=false;function setBtn(id,on){let e=document.getElementById(id);if(!e)return;e.className='ctlbtn '+(on?'ctlon':'ctloff');}function updWebUi(){let we=document.getElementById('webEnable');if(we){we.textContent=web.en?'WEB ON':'WEB OFF';we.className='ctlbtn '+(web.en?'ctlon':'ctloff');}let rt=document.getElementById('remoteTx12');if(rt){rt.textContent=remoteTx12?'Remote TX12 ON':'Remote TX12 OFF';rt.className='ctlbtn '+(remoteTx12?'ctlon':'ctloff');}setBtn('webArm',web.arm);setBtn('webIgn',web.ign);setBtn('webLight',web.light);setBtn('webStarter',web.starter);document.getElementById('gearR').className='ctlbtn '+(web.gear==-1?'ctlon':'ctloff');document.getElementById('gearN').className='ctlbtn '+(web.gear==0?'ctlon':'ctloff');document.getElementById('gearF').className='ctlbtn '+(web.gear==1?'ctlon':'ctloff');let srcLine=(uiSource==='TX12'?'REMOTE TX12 ACTIVE\\n':(uiSource==='CRSF'?'CRSF ACTIVE\\n':(web.en?'WEB ACTIVE\\n':'')));document.getElementById('webVals').textContent=srcLine+'thr='+web.thr.toFixed(2)+' brake force='+web.brake.toFixed(2)+' steer='+web.steer.toFixed(2)+' gear='+(web.gear<0?'R':web.gear>0?'F':'N');document.getElementById('keyW').className=keyState.w?'keyon':'';document.getElementById('keyA').className=keyState.a?'keyon':'';document.getElementById('keyS').className=keyState.s?'keyon':'';document.getElementById('keyD').className=keyState.d?'keyon':'';document.getElementById('spd1').className=speedLevel==1?'keyon':'';document.getElementById('spd2').className=speedLevel==2?'keyon':'';document.getElementById('spd3').className=speedLevel==3?'keyon':'';document.getElementById('keyVals').textContent='speed: '+speedLevel+' ('+Math.round(speedVals[speedLevel]*100)+'%)';}function localBlocked(){return remoteTx12;}function joyMove(x,y){if(localBlocked())return;let r=joy.getBoundingClientRect();let cx=r.left+r.width/2,cy=r.top+r.height/2;let dx=x-cx,dy=y-cy;let max=r.width/2-28;let len=Math.sqrt(dx*dx+dy*dy);if(len>max){dx=dx/len*max;dy=dy/len*max;}knob.style.left=(r.width/2-27+dx)+'px';knob.style.top=(r.height/2-27+dy)+'px';web.steer=Math.max(-1,Math.min(1,dx/max));let yv=Math.max(-1,Math.min(1,-dy/max));if(yv>=0){web.thr=yv;web.brake=0;}else{web.thr=0;web.brake=-yv;}updWebUi();}function joyCenter(){let r=joy.getBoundingClientRect();knob.style.left=(r.width/2-27)+'px';knob.style.top=(r.height/2-27)+'px';web.steer=0;web.thr=0;web.brake=0;updWebUi();}function joyShowCmd(steer,thr,brake){let r=joy.getBoundingClientRect();let max=r.width/2-28;let st=Math.max(-1,Math.min(1,steer));let th=Math.max(0,Math.min(1,thr));let br=Math.max(0,Math.min(1,brake));let yv=th>0?th:-br;let dx=st*max;let dy=-yv*max;knob.style.left=(r.width/2-27+dx)+'px';knob.style.top=(r.height/2-27+dy)+'px';}function joyShowVisual(visualSteer,thr,brake){let r=joy.getBoundingClientRect();let max=r.width/2-28;let vs=Math.max(-1,Math.min(1,visualSteer));let th=Math.max(0,Math.min(1,thr));let br=Math.max(0,Math.min(1,brake));let yv=th>0?th:-br;let dx=vs*max;let dy=-yv*max;knob.style.left=(r.width/2-27+dx)+'px';knob.style.top=(r.height/2-27+dy)+'px';}function applyKeys(){if(localBlocked()){keyState.w=false;keyState.a=false;keyState.s=false;keyState.d=false;web.thr=0;web.brake=0;web.steer=0;updWebUi();return;}let p=speedVals[speedLevel];if(keyState.w&&!keyState.s){web.thr=p;web.brake=0;}else if(keyState.s&&!keyState.w){web.thr=0;web.brake=p;}else if(!dragging){web.thr=0;web.brake=0;}if(keyState.a&&!keyState.d){web.steer=-1;}else if(keyState.d&&!keyState.a){web.steer=1;}else if(!dragging){web.steer=0;}updWebUi();}function setKey(k,v){if(k==='w')keyState.w=v;if(k==='a')keyState.a=v;if(k==='s')keyState.s=v;if(k==='d')keyState.d=v;applyKeys();}function setupHoldButton(id,k){let e=document.getElementById(id);e.addEventListener('pointerdown',ev=>{ev.preventDefault();setKey(k,true);});e.addEventListener('pointerup',ev=>{ev.preventDefault();setKey(k,false);});e.addEventListener('pointerleave',ev=>{setKey(k,false);});e.addEventListener('pointercancel',ev=>{setKey(k,false);});}async function setRemoteTx12(on){try{let r=await fetch('/remote_tx12?en='+(on?1:0),{cache:'no-store'});let j=await r.json();remoteTx12=!!j.remote_tx12_enabled;if(remoteTx12){web.en=false;webLastSentEnabled=false;web.arm=false;web.stop=false;web.thr=0;web.brake=0;web.steer=0;web.starter=false;keyState.w=false;keyState.a=false;keyState.s=false;keyState.d=false;joyCenter();}updWebUi();let s=document.getElementById('webState');if(s)s.textContent='Remote TX12 '+(remoteTx12?'ON':'OFF');}catch(e){let s=document.getElementById('webState');if(s)s.textContent='Remote TX12 ERR '+e;}}joy.addEventListener('pointerdown',e=>{if(localBlocked())return;dragging=true;joy.setPointerCapture(e.pointerId);joyMove(e.clientX,e.clientY);});joy.addEventListener('pointermove',e=>{if(dragging)joyMove(e.clientX,e.clientY);});joy.addEventListener('pointerup',e=>{dragging=false;joyCenter();applyKeys();});joy.addEventListener('pointercancel',e=>{dragging=false;joyCenter();applyKeys();});document.getElementById('webEnable').onclick=()=>{if(remoteTx12){return;}web.en=!web.en;if(!web.en){web.arm=false;web.stop=false;web.thr=0;web.brake=0;web.steer=0;web.starter=false;joyCenter();}updWebUi();};document.getElementById('remoteTx12').onclick=()=>{setRemoteTx12(!remoteTx12);};document.getElementById('webStop').onclick=()=>{web.stop=true;web.arm=false;web.thr=0;web.brake=0;web.steer=0;web.starter=false;joyCenter();updWebUi();setTimeout(()=>{web.stop=false;updWebUi();},500);};document.getElementById('webArm').onclick=()=>{if(remoteTx12)return;web.arm=!web.arm;updWebUi();};document.getElementById('webIgn').onclick=()=>{if(remoteTx12)return;web.ign=!web.ign;updWebUi();};document.getElementById('webLight').onclick=()=>{if(remoteTx12)return;web.light=!web.light;updWebUi();};document.getElementById('gearR').onclick=()=>{if(remoteTx12)return;web.gear=-1;updWebUi();};document.getElementById('gearN').onclick=()=>{if(remoteTx12)return;web.gear=0;updWebUi();};document.getElementById('gearF').onclick=()=>{if(remoteTx12)return;web.gear=1;updWebUi();};document.getElementById('webStarter').addEventListener('pointerdown',()=>{if(remoteTx12)return;web.starter=true;updWebUi();});document.getElementById('webStarter').addEventListener('pointerup',()=>{web.starter=false;updWebUi();});document.getElementById('webStarter').addEventListener('pointercancel',()=>{web.starter=false;updWebUi();});setupHoldButton('keyW','w');setupHoldButton('keyA','a');setupHoldButton('keyS','s');setupHoldButton('keyD','d');document.getElementById('spd1').onclick=()=>{speedLevel=1;applyKeys();};document.getElementById('spd2').onclick=()=>{speedLevel=2;applyKeys();};document.getElementById('spd3').onclick=()=>{speedLevel=3;applyKeys();};window.addEventListener('keydown',e=>{let k=e.key.toLowerCase();if(['w','a','s','d','1','2','3'].includes(k))e.preventDefault();if(remoteTx12)return;if(k==='w'||k==='a'||k==='s'||k==='d')setKey(k,true);if(k==='1'){speedLevel=1;applyKeys();}if(k==='2'){speedLevel=2;applyKeys();}if(k==='3'){speedLevel=3;applyKeys();}});window.addEventListener('keyup',e=>{let k=e.key.toLowerCase();if(k==='w'||k==='a'||k==='s'||k==='d'){e.preventDefault();setKey(k,false);}});window.addEventListener('blur',()=>{keyState.w=false;keyState.a=false;keyState.s=false;keyState.d=false;web.thr=0;web.brake=0;web.steer=0;web.starter=false;joyCenter();});window.addEventListener('resize',()=>{fitMainMiniMapToLayout();upd();});async function sendWeb(){try{if(remoteTx12){webLastSentEnabled=false;return;}if(!web.en&&!web.stop&&!webLastSentEnabled){return;}let q='src=web&en='+(web.en?1:0)+'&steer='+web.steer.toFixed(3)+'&thr='+web.thr.toFixed(3)+'&brake='+web.brake.toFixed(3)+'&gear='+web.gear+'&arm='+(web.arm?1:0)+'&stop='+(web.stop?1:0)+'&ign='+(web.ign?1:0)+'&starter='+(web.starter?1:0)+'&light='+(web.light?1:0);let r=await fetch('/webcontrol?'+q,{cache:'no-store'});let j=await r.json();webLastSentEnabled=web.en||web.stop;document.getElementById('webState').textContent='SRC WEB '+(j.enabled?'OK':'OFF')+' '+j.age_ms+'ms\\n'+returnLine;}catch(e){document.getElementById('webState').textContent='WEB ERR '+e;}}";
  h += "let camFrame=document.getElementById('camFrame'),camState=document.getElementById('camState');const go2rtcUrl='http://";
  h += GO2RTC_HOST;
  h += ":";
  h += String(GO2RTC_PORT);
  h += "/webrtc.html?src=";
  h += GO2RTC_STREAM;
  h += "&media=video+audio';";
  h += "function startCamWebrtc(){let fr=document.getElementById('camFrame');let st=document.getElementById('camState');if(fr){fr.style.display='block';fr.src=go2rtcUrl;}if(st)st.textContent='';}";
  h += "function openGo2rtc(){window.open('/video','quadrc_video_hud');let st=document.getElementById('camState');if(st)st.textContent='';}";
  h += "function stopCam(){let fr=document.getElementById('camFrame');let st=document.getElementById('camState');if(fr){fr.removeAttribute('src');fr.style.display='none';}if(st)st.textContent='';}";
  h += "document.getElementById('camStartWebrtc').onclick=startCamWebrtc;document.getElementById('camOpenGo2rtc').onclick=openGo2rtc;document.getElementById('camStop').onclick=stopCam;setupMainMiniMap();joyCenter();updWebUi();if(!ADV_PAGE){setInterval(sendWeb,100);}setInterval(upd,300);upd();";
  h += "function arEl(id){return document.getElementById(id);}function arSet(id,v){let e=arEl(id);if(e)e.value=v;}function arVal(id){let e=arEl(id);return e?e.value:'';}";
  h += "async function loadAutoReturnConfig(){if(!arEl('arWait'))return;let msg=arEl('arCfgMsg');try{let r=await fetch('/auto_return_config',{cache:'no-store'});let j=await r.json();arSet('arWait',j.wait_s);arSet('arGps',j.gps_timeout_s);arSet('arStep',j.breadcrumb_step_m);arSet('arMinSpeed',j.min_record_speed_mps);arSet('arMinPts',j.min_points);arSet('arWpRad',j.wp_radius_m);arSet('arTurnOk',j.turn_ok_deg);arSet('arTurnAbort',j.turn_abort_m);arSet('arTurnMax',j.turn_max_s);arSet('arTurnPulse',j.turn_pulse_s);arSet('arTurnThr',j.turn_throttle);arSet('arFollowThr',j.follow_throttle);arSet('arTargetSpeed',j.target_speed_kmh);arSet('arPulsePeriod',j.pulse_period_s);arSet('arPulseDuty',j.pulse_duty_pct);arSet('arSteerFull',j.steer_full_error_deg);arSet('arLineGain',j.line_gain_deg_per_m);arSet('arRealDrive',j.real_drive?1:0);if(msg)msg.textContent='AUTO RETURN config loaded: speed='+j.target_speed_kmh+' km/h, thr='+j.follow_throttle+', pulse='+j.pulse_period_s+'s/'+j.pulse_duty_pct+'%';}catch(e){if(msg)msg.textContent='AUTO RETURN config ERR '+e;}}";
  h += "async function saveAutoReturnConfig(){let msg=arEl('arCfgMsg');let p=new URLSearchParams();p.set('wait_s',arVal('arWait'));p.set('gps_s',arVal('arGps'));p.set('step_m',arVal('arStep'));p.set('min_speed_mps',arVal('arMinSpeed'));p.set('min_pts',arVal('arMinPts'));p.set('wp_radius_m',arVal('arWpRad'));p.set('turn_ok_deg',arVal('arTurnOk'));p.set('turn_abort_m',arVal('arTurnAbort'));p.set('turn_max_s',arVal('arTurnMax'));p.set('turn_pulse_s',arVal('arTurnPulse'));p.set('turn_thr',arVal('arTurnThr'));p.set('follow_thr',arVal('arFollowThr'));p.set('target_speed',arVal('arTargetSpeed'));p.set('pulse_period',arVal('arPulsePeriod'));p.set('pulse_duty',arVal('arPulseDuty'));p.set('steer_full',arVal('arSteerFull'));p.set('line_gain',arVal('arLineGain'));p.set('real_drive',arVal('arRealDrive'));try{let r=await fetch('/auto_return_config',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:p});let j=await r.json();if(msg)msg.textContent='AUTO RETURN config saved: speed='+j.target_speed_kmh+' km/h, thr='+j.follow_throttle+', pulse='+j.pulse_period_s+'s/'+j.pulse_duty_pct+'%';pollReturnMode();}catch(e){if(msg)msg.textContent='AUTO RETURN config SAVE ERR '+e;}}";
  h += "loadAutoReturnConfig();";
  h += "function setReturnLine(id,j){let wait=Math.round((j.wait_left_ms||0)/1000);returnLine='RET '+(j.enabled?'ON':'OFF')+' '+(j.state||'--')+' p'+(j.points||0)+' '+(j.ready?'ready':'no')+(wait>0?' w'+wait+'s':'');let el=document.getElementById(id);if(el){let detail=returnLine+' spd='+Number(j.cfg_target_speed||0).toFixed(1)+' pulse='+Number(j.cfg_pulse_period||0).toFixed(1)+'s/'+Number(j.cfg_pulse_duty||0).toFixed(0)+'%';el.textContent=(id==='returnModeMain')?returnLine:detail;el.className='mono '+(j.enabled?'ok':'bad');}}function setReturnBtns(onId,offId,en){let on=document.getElementById(onId);let off=document.getElementById(offId);if(on)on.className=en?'ctlon':'';if(off)off.className=en?'danger':'ctlon';}async function pollReturnMode(){try{let r=await fetch('/auto_return_status',{cache:'no-store'});if(!r.ok)throw new Error('HTTP '+r.status);let j=await r.json();setReturnLine('returnModeMain',j);setReturnLine('returnModeAdv',j);setReturnBtns('returnBtnOnMain','returnBtnOffMain',!!j.enabled);setReturnBtns('returnBtnOnAdv','returnBtnOffAdv',!!j.enabled);if(typeof updateWebStateText==='function')updateWebStateText();}catch(e){returnLine='RETURN ERR '+e;['returnModeMain','returnModeAdv'].forEach(id=>{let el=document.getElementById(id);if(el)el.textContent=returnLine;});if(typeof updateWebStateText==='function')updateWebStateText();}}";
  h += "['returnBtnOnMain','returnBtnOffMain','returnBtnOnAdv','returnBtnOffAdv'].forEach(id=>{let b=document.getElementById(id);if(b)b.addEventListener('click',()=>setTimeout(pollReturnMode,300));});setInterval(pollReturnMode,1000);pollReturnMode();";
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


String jsonNum(double v, uint8_t decimals) {
  if (!isfinite(v)) return "0";
  return String(v, (unsigned int)decimals);
}

String jsonEscape(const String &in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '\\') out += "\\\\";
    else if (c == '"') out += "\\\"";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if ((uint8_t)c < 0x20) out += ' ';
    else out += c;
  }
  return out;
}

void sendNoStoreJson(int code, const String &payload) {
  server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
  server.sendHeader("Pragma", "no-cache");
  server.sendHeader("Expires", "0");
  server.sendHeader("Connection", "close");
  server.send(code, "application/json; charset=utf-8", payload);
}

String statusJson() {
  String j;
  j.reserve(12400);

  float crsfCmdSteer = normalizeSigned(cfg.steering);
  float steer = webControlActive() ? constrain(webSteer, -1.0f, 1.0f) : crsfCmdSteer;
  float crsfCmdThrottle = 0.0f;
  float crsfCmdBrake = 0.0f;
  float crsfCh3Signed = 0.0f;
  splitCrsfCh3ThrottleBrake(crsfCmdThrottle, crsfCmdBrake, &crsfCh3Signed);
  int8_t crsfIgnLightPos = readThreePosition(cfg.ignition);
  int8_t crsfCmdGear = readThreePosition(cfg.gear);
  bool crsfCmdArm = readSwitchHigh(cfg.arm);
  bool crsfCmdStarter = readSwitchHigh(cfg.starter);
  uint16_t target = steeringTargetAdc(steer);
  uint16_t steerAdc = analogRead(STEER_HALL_PIN);
  uint32_t autoReturnWaitLeftMsForStatus = 0;
  if (autoReturnState == AUTO_RETURN_WAIT_LINK) {
    uint32_t waited = millis() - autoReturnStateSinceMs;
    autoReturnWaitLeftMsForStatus = waited >= autoReturnWaitMs ? 0 : (autoReturnWaitMs - waited);
  }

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
  j += "\"reset_reason\":\"" + jsonEscape(lastResetReasonText) + "\",";
  j += "\"wdt_timeout_ms\":" + String(MAIN_WDT_TIMEOUT_MS) + ",";
  j += "\"heartbeat_timeout_ms\":" + String(HEARTBEAT_TIMEOUT_MS) + ",";
  j += "\"rtc_boot_counter\":" + String(rtcSnap.bootCounter) + ",";
  j += "\"rtc_hb_reboots\":" + String(rtcSnap.heartbeatRebootCounter) + ",";
  j += "\"ota_in_progress\":" + String(otaInProgress ? "true" : "false") + ",";
  j += "\"web_control_enabled\":" + String(webControlEnabled ? "true" : "false") + ",";
  j += "\"web_control_alive\":" + String(webControlAlive() ? "true" : "false") + ",";
  j += "\"web_control_active\":" + String(webControlActive() ? "true" : "false") + ",";
  j += "\"remote_tx12_enabled\":" + String(remoteTx12Enabled ? "true" : "false") + ",";
  j += "\"web_control_source_tx12\":" + String(webControlSourceTx12 ? "true" : "false") + ",";
  j += "\"return_enabled\":" + String(autoReturnEnabled ? "true" : "false") + ",";
  j += "\"return_state\":\"" + String(autoReturnStateName()) + "\",";
  j += "\"return_ready\":" + String(autoReturnReady() ? "true" : "false") + ",";
  j += "\"return_points\":" + String(autoReturnCount) + ",";
  j += "\"return_wait_left_ms\":" + String(autoReturnWaitLeftMsForStatus) + ",";
  j += "\"return_gps_ready\":" + String(autoReturnGpsReady() ? "true" : "false") + ",";
  j += "\"return_status\":\"" + jsonEscape(autoReturnStatusText) + "\",";
  j += "\"control_source\":\"" + webControlSourceName() + "\",";
  j += "\"unified_ch3_thr\":" + jsonNum(crsfCmdThrottle, 3) + ",";
  j += "\"unified_ch3_brake\":" + jsonNum(crsfCmdBrake, 3) + ",";
  j += "\"unified_ch6_pos\":" + String(crsfIgnLightPos) + ",";
  j += "\"unified_ch6_ign\":" + String((crsfIgnLightPos >= 0) ? "true" : "false") + ",";
  j += "\"unified_ch6_light\":" + String((crsfIgnLightPos > 0) ? "true" : "false") + ",";
  j += "\"crsf_steer\":" + jsonNum(crsfCmdSteer, 3) + ",";
  j += "\"crsf_thr\":" + jsonNum(crsfCmdThrottle, 3) + ",";
  j += "\"crsf_brake\":" + jsonNum(crsfCmdBrake, 3) + ",";
  j += "\"crsf_ch3_us\":" + String(crsf.us[2]) + ",";
  j += "\"crsf_ch3_signed\":" + jsonNum(crsfCh3Signed, 3) + ",";
  j += "\"crsf_gear\":" + String(crsfCmdGear) + ",";
  j += "\"crsf_arm_cmd\":" + String(crsfCmdArm ? "true" : "false") + ",";
  j += "\"crsf_ign_cmd\":" + String((crsfIgnLightPos >= 0) ? "true" : "false") + ",";
  j += "\"crsf_light_cmd\":" + String((crsfIgnLightPos > 0) ? "true" : "false") + ",";
  j += "\"crsf_starter_cmd\":" + String(crsfCmdStarter ? "true" : "false") + ",";
  j += "\"web_control_age_ms\":" + String(webControlLastMs ? (millis() - webControlLastMs) : 999999UL) + ",";
  j += "\"web_steer\":" + jsonNum(webSteer, 3) + ",";
  j += "\"web_thr\":" + jsonNum(webThrottle, 3) + ",";
  j += "\"web_brake\":" + jsonNum(webBrake, 3) + ",";
  j += "\"web_gear\":" + String(webGear) + ",";
  bool linkStatsFresh = (millis() - crsf.lastLinkStatsMs) <= 1000;
  j += "\"link_stats_fresh\":" + String(linkStatsFresh ? "true" : "false") + ",";
  j += "\"uplink_rssi_1\":" + String(crsf.uplinkRssi1) + ",";
  j += "\"uplink_rssi_2\":" + String(crsf.uplinkRssi2) + ",";
  j += "\"uplink_lq\":" + String(crsf.uplinkLq) + ",";
  j += "\"uplink_snr\":" + String(crsf.uplinkSnr) + ",";
  j += "\"compass_ok\":" + String(canCompassOk ? "true" : "false") + ",";
  j += "\"compass_seen\":" + String(canCompassSeen ? "true" : "false") + ",";
  j += "\"compass_age_ms\":" + String(canCompassSeen ? (millis() - canCompassLastMs) : 999999UL) + ",";
  j += "\"compass_heading\":" + jsonNum(canCompassHeadingDeg, 1) + ",";
  j += "\"attitude_ok\":" + String(mpuOk ? "true" : "false") + ",";
  j += "\"pitch_deg\":" + jsonNum(mpuPitchDeg, 1) + ",";
  j += "\"roll_deg\":" + jsonNum(mpuRollDeg, 1) + ",";
  j += "\"mpu_good\":" + String(mpuGoodReads) + ",";
  j += "\"mpu_bad\":" + String(mpuBadReads) + ",";
  j += "\"mpu_ax\":" + jsonNum(mpuAccX, 3) + ",";
  j += "\"mpu_ay\":" + jsonNum(mpuAccY, 3) + ",";
  j += "\"mpu_az\":" + jsonNum(mpuAccZ, 3) + ",";
  j += "\"mpu_raw_pitch\":" + jsonNum(mpuRawPitchDeg, 1) + ",";
  j += "\"mpu_raw_roll\":" + jsonNum(mpuRawRollDeg, 1) + ",";
  j += "\"mpu_pitch_offset\":" + jsonNum(mpuPitchOffsetDeg, 1) + ",";
  j += "\"mpu_roll_offset\":" + jsonNum(mpuRollOffsetDeg, 1) + ",";
  j += "\"compass_node\":" + String(canCompassNodeId) + ",";
  j += "\"compass_sensor\":" + String(canCompassSensorId) + ",";
  j += "\"mag_x\":" + jsonNum(canMagX, 5) + ",";
  j += "\"mag_y\":" + jsonNum(canMagY, 5) + ",";
  j += "\"mag_z\":" + jsonNum(canMagZ, 5) + ",";
  j += "\"compass_cal_active\":" + String(compassCalActive ? "true" : "false") + ",";
  j += "\"compass_cal_samples\":" + String(compassCalSamples) + ",";
  j += "\"compass_min_x\":" + jsonNum(compassMinX, 5) + ",";
  j += "\"compass_max_x\":" + jsonNum(compassMaxX, 5) + ",";
  j += "\"compass_min_y\":" + jsonNum(compassMinY, 5) + ",";
  j += "\"compass_max_y\":" + jsonNum(compassMaxY, 5) + ",";
  j += "\"compass_min_z\":" + jsonNum(compassMinZ, 5) + ",";
  j += "\"compass_max_z\":" + jsonNum(compassMaxZ, 5) + ",";
  j += "\"compass_off_x\":" + jsonNum(compassOffsetX, 5) + ",";
  j += "\"compass_off_y\":" + jsonNum(compassOffsetY, 5) + ",";
  j += "\"compass_off_z\":" + jsonNum(compassOffsetZ, 5) + ",";
  j += "\"compass_scale_x\":" + jsonNum(compassScaleX, 3) + ",";
  j += "\"compass_scale_y\":" + jsonNum(compassScaleY, 3) + ",";
  j += "\"compass_heading_offset\":" + jsonNum(compassHeadingOffsetDeg, 1) + ",";
  j += "\"compass_orientation\":" + String(compassOrientation) + ",";
  j += "\"compass_orientation_name\":\"" + jsonEscape(String(compassOrientationName(compassOrientation))) + "\",";
  j += "\"compass_scale_z\":" + jsonNum(compassScaleZ, 3) + ",";
  j += "\"can_started\":" + String(canCompassStarted ? "true" : "false") + ",";
  j += "\"can_install_err\":" + String(canInstallErr) + ",";
  j += "\"can_start_err\":" + String(canStartErr) + ",";
  j += "\"can_update_calls\":" + String(canUpdateCalls) + ",";
  j += "\"can_bus_state\":" + String(canBusState) + ",";
  j += "\"can_msgs_to_rx\":" + String(canMsgsToRx) + ",";
  j += "\"can_msgs_to_tx\":" + String(canMsgsToTx) + ",";
  j += "\"can_tx_failed\":" + String(canTxFailed) + ",";
  j += "\"can_rx_missed\":" + String(canRxMissed) + ",";
  j += "\"can_bus_error\":" + String(canBusError) + ",";
  j += "\"can_arb_lost\":" + String(canArbLost) + ",";
  j += "\"can_rx\":" + String(canRxFrames) + ",";
  j += "\"can_tx\":" + String(canTxFrames) + ",";
  j += "\"can_alloc_req\":" + String(canAllocReqFrames) + ",";
  j += "\"can_alloc_resp\":" + String(canAllocRespFrames) + ",";
  j += "\"can_alloc_req_b0\":" + String(canAllocReqB0) + ",";
  j += "\"can_alloc_req_b1\":" + String(canAllocReqB1) + ",";
  j += "\"can_alloc_resp_b0\":" + String(canAllocRespB0) + ",";
  j += "\"can_alloc_resp_b1\":" + String(canAllocRespB1) + ",";
  j += "\"can_alloc_uid_len\":" + String(canAllocUidLen) + ",";
  j += "\"can_alloc_payload_len\":" + String(canAllocLastPayloadLen) + ",";
  j += "\"can_alloc_stage\":" + String(canAllocLastAcceptedStage) + ",";
  j += "\"can_alloc_requested_node\":" + String(canAllocRequestedNodeId) + ",";
  j += "\"can_alloc_stage_mismatch\":" + String(canAllocStageMismatch) + ",";
  j += "\"can_alloc_timeout_resets\":" + String(canAllocTimeoutResets) + ",";
  j += "\"can_alloc_multi_frames\":" + String(canAllocMultiRespFrames) + ",";
  j += "\"can_mag_frames\":" + String(canMagFrames) + ",";
  j += "\"can_last_id\":" + String(canLastId) + ",";
  j += "\"can_last_type\":" + String(canLastTypeId) + ",";
  j += "\"can_last_src\":" + String(canLastSrcNodeId) + ",";
  j += "\"can_last_dlc\":" + String(canLastDlc) + ",";
  j += "\"can_last_rx_age\":" + String(canLastRxMs ? (millis() - canLastRxMs) : 999999UL) + ",";
  j += "\"can_last_tx_age\":" + String(canLastTxMs ? (millis() - canLastTxMs) : 999999UL) + ",";
  j += "\"gps_valid\":" + String(gps.valid ? "true" : "false") + ",";
  j += "\"gps_fix\":" + String(gps.fix ? "true" : "false") + ",";
  j += "\"gps_fix_type\":" + String(gps.fixType) + ",";
  j += "\"gps_sv\":" + String(gps.numSV) + ",";
  j += "\"gps_lat\":" + jsonNum(gps.lat, 7) + ",";
  j += "\"gps_lon\":" + jsonNum(gps.lon, 7) + ",";
  j += "\"gps_speed_kmh\":" + jsonNum(gps.gSpeedMS * 3.6, 2) + ",";
  j += "\"gps_age_ms\":" + String(gps.lastPvtMs ? (millis() - gps.lastPvtMs) : 999999UL) + ",";
  j += "\"gps_good_pvt\":" + String(gps.goodPvt) + ",";
  j += "\"steer_adc\":" + String(steerAdc) + ",";
  j += "\"steer_target\":" + String(target) + ",";
  j += "\"steer_drive_dir\":" + String((steerDriveSignedDuty > 0) ? 1 : ((steerDriveSignedDuty < 0) ? -1 : 0)) + ",";
  j += "\"steer_drive_duty\":" + String((uint16_t)abs((int)steerDriveSignedDuty)) + ",";
  j += "\"steer_rpwm_active\":" + String((steerDriveSignedDuty > 0) ? "true" : "false") + ",";
  j += "\"steer_lpwm_active\":" + String((steerDriveSignedDuty < 0) ? "true" : "false") + ",";
  j += "\"steer_pct\":" + jsonNum(adcToSteerPct(steerAdc), 2) + ",";
  j += "\"steer_target_pct\":" + jsonNum(adcToSteerPct(target), 2) + ",";
  j += "\"speed_hz\":" + jsonNum(speedHz, 3) + ",";
  j += "\"speed_kmh\":" + jsonNum(speedKmh, 3) + ",";
  j += "\"odo_total_km\":" + jsonNum(odometerTotalKm, 3) + ",";
  j += "\"odo_session_km\":" + jsonNum(odometerSessionKm, 3) + ",";
  j += "\"battery_v\":" + jsonNum(batteryVoltage, 2) + ",";
  j += "\"battery_percent\":" + jsonNum(batteryPercent, 1) + ",";
  j += "\"battery_raw_v\":" + jsonNum(batteryVoltageRaw, 2) + ",";
  j += "\"battery_cal_factor\":" + jsonNum(batteryCalFactor, 5) + ",";
  j += "\"battery_adc_v\":" + jsonNum(batteryAdcVoltage, 3) + ",";
  j += "\"battery_low\":" + String(batteryLow ? "true" : "false") + ",";
  j += "\"battery_low_threshold\":" + jsonNum(BATTERY_LOW_THRESHOLD_V, 2) + ",";
  j += "\"battery_low_release\":" + jsonNum(BATTERY_LOW_RELEASE_V, 2) + ",";
  j += "\"battery_filter_alpha\":" + jsonNum(BATTERY_FILTER_ALPHA, 2) + ",";
  j += "\"low_battery_relay\":" + String(lowBatteryRelayState ? "true" : "false") + ",";
  j += "\"battery2_v\":" + jsonNum(battery2Voltage, 2) + ",";
  j += "\"battery2_percent\":" + jsonNum(battery2Percent, 1) + ",";
  j += "\"battery2_raw_v\":" + jsonNum(battery2VoltageRaw, 2) + ",";
  j += "\"battery2_adc_v\":" + jsonNum(battery2AdcVoltage, 3) + ",";
  j += "\"battery2_low\":" + String(battery2Low ? "true" : "false") + ",";
  j += "\"battery2_low_threshold\":" + jsonNum(BATTERY2_LOW_THRESHOLD_V, 2) + ",";
  j += "\"battery2_low_release\":" + jsonNum(BATTERY2_LOW_RELEASE_V, 2) + ",";
  j += "\"battery2_filter_alpha\":" + jsonNum(BATTERY2_FILTER_ALPHA, 2) + ",";
  j += "\"low_battery2_relay\":" + String(lowBattery2RelayState ? "true" : "false") + ",";
  j += "\"fuel_ads_ok\":" + String(fuelAds1015Ok ? "true" : "false") + ",";
  j += "\"fuel_sensor_open\":" + String(fuelSensorOpen ? "true" : "false") + ",";
  j += "\"fuel_sensor_short\":" + String(fuelSensorShort ? "true" : "false") + ",";
  j += "\"fuel_sensor_ok\":" + String((fuelAds1015Ok && !fuelSensorOpen && !fuelSensorShort) ? "true" : "false") + ",";
  j += "\"fuel_diag\":\"" + String(!fuelAds1015Ok ? "ADS_OFF" : (fuelSensorOpen ? "SENSOR_OPEN" : (fuelSensorShort ? "SENSOR_SHORT" : "OK"))) + "\",";
  j += "\"fuel_percent\":" + jsonNum((fuelAds1015Ok && !fuelSensorOpen && !fuelSensorShort) ? fuelPercent : 0.0f, 1) + ",";
  j += "\"fuel_percent_raw\":" + jsonNum((fuelAds1015Ok && !fuelSensorOpen && !fuelSensorShort) ? fuelPercentRaw : 0.0f, 1) + ",";
  j += "\"fuel_voltage\":" + jsonNum(fuelAds1015Ok ? fuelAdcVoltage : 0.0f, 4) + ",";
  j += "\"fuel_sender_ohm\":" + jsonNum(fuelAds1015Ok ? fuelSenderOhm : 0.0f, 1) + ",";
  j += "\"fuel_ads_raw\":" + String(fuelAds1015Ok ? fuelAdsRaw : 0) + ",";
  j += "\"fuel_good\":" + String(fuelGoodReads) + ",";
  j += "\"fuel_bad\":" + String(fuelBadReads) + ",";
  j += "\"fuel_age_ms\":" + String((fuelAds1015Ok && fuelLastGoodMs) ? (millis() - fuelLastGoodMs) : 999999UL) + ",";
  j += "\"mission_loaded\":" + String(missionLoaded ? "true" : "false") + ",";
  j += "\"mission_running\":" + String(missionRunning ? "true" : "false") + ",";
  j += "\"mission_paused\":" + String(missionPaused ? "true" : "false") + ",";
  j += "\"mission_completed\":" + String(missionCompleted ? "true" : "false") + ",";
  j += "\"mission_failsafe\":" + String(missionFailsafe ? "true" : "false") + ",";
  j += "\"mission_status\":\"" + jsonEscape(missionStatusText) + "\",";
  j += "\"mission_wp_count\":" + String(missionWpCount) + ",";
  j += "\"mission_current_wp\":" + String(missionCurrentWp) + ",";
  j += "\"mission_dist_m\":" + jsonNum(missionDistanceToWpM, 1) + ",";
  j += "\"mission_bearing\":" + jsonNum(missionBearingToWpDeg, 1) + ",";
  j += "\"mission_heading_error\":" + jsonNum(missionHeadingErrorDeg, 1) + ",";
  j += "\"mission_cmd_steer\":" + jsonNum(missionCmdSteer, 3) + ",";
  j += "\"mission_cmd_throttle\":" + jsonNum(missionCmdThrottle, 3) + ",";
  j += "\"mission_cmd_gear\":" + String(missionCmdGear) + ",";
  j += "\"mission_pulse_on\":" + String(missionPulseOn ? "true" : "false") + ",";
  j += "\"mission_speed_kmh\":" + jsonNum(missionCurrentSpeedKmh, 2) + ",";
  j += "\"mission_xtrack_m\":" + jsonNum(missionCrossTrackM, 1) + ",";
  j += "\"mission_pause_reason\":\"" + jsonEscape(missionPauseReason) + "\",";
  j += "\"mission_thr_pct\":" + jsonNum(missionThrottlePct, 1) + ",";
  j += "\"mission_target_speed\":" + jsonNum(missionTargetSpeedKmh, 1) + ",";
  j += "\"mission_pulse_period\":" + jsonNum(missionPulsePeriodS, 1) + ",";
  j += "\"mission_pulse_duty\":" + jsonNum(missionPulseDutyPct, 1) + ",";
  j += "\"mission_turn_error\":" + jsonNum(missionTurnOnlyErrorDeg, 1) + ",";
  j += "\"packets\":" + String(crsf.goodPackets) + ",";
  j += "\"crcFails\":" + String(crsf.crcFails) + ",";
  j += "\"badFrames\":" + String(crsf.badFrames) + ",";
  j += "\"servo_throttle_us\":" + String(currentServoThrottleUs) + ",";
  j += "\"servo_brake_us\":" + String(currentServoBrakeUs) + ",";
  j += "\"servo_gear_us\":" + String(currentServoGearUs) + ",";
  j += "\"throttle_cmd01\":" + jsonNum(currentThrottleCmd01, 3) + ",";
  j += "\"brake_cmd01\":" + jsonNum(currentBrakeCmd01, 3) + ",";
  j += "\"throttle_mode\":" + String(cfg.throttleInputMode) + ",";
  j += "\"brake_mode\":" + String(cfg.brakeInputMode) + ",";
  j += "\"gear_mode\":" + String(cfg.gearInputMode) + ",";
  j += "\"companion_relay_pin\":" + String(COMPANION_RELAY_PIN) + ",";
  j += "\"companion_relay_active_low\":true,";
  j += "\"companion_relay_on\":" + String((digitalRead(COMPANION_RELAY_PIN) == LOW) ? "true" : "false") + ",";
  j += "\"companion_reboot_active\":" + String(companionRebootActive ? "true" : "false") + ",";
  j += "\"companion_reboot_stage\":" + String(companionRebootStage) + ",";
  j += "\"companion_reboot_stage_name\":\"" + jsonEscape(String(companionRebootStageName())) + "\",";
  j += "\"companion_reboot_left_ms\":" + String(companionRebootStageLeftMs(millis())) + ",";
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
  addKV(s, "compass.orientation", String(compassOrientation));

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

  if (getIntKV(txt, "compass.orientation", v, 0, COMPASS_ORIENT_MAX)) {
    compassOrientation = (uint8_t)v;
    compassHeadingOffsetDeg = 0.0f;
    saveCompassCalibration();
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
    server.sendHeader("Location", "/advanced_settings", true);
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
  out += "Battery1 ADC pin: GPIO" + String(BATTERY_ADC_PIN) + "\n";
#if LOW_BATTERY_RELAY_PIN >= 0
  out += "Battery1 low relay pin: GPIO" + String(LOW_BATTERY_RELAY_PIN) + "\n";
#else
  out += "Battery1 low relay pin: DISABLED\n";
#endif
  out += "Battery1 low threshold: " + String(BATTERY_LOW_THRESHOLD_V, 2) + " V\n";
  out += "Battery1 low release: " + String(BATTERY_LOW_RELEASE_V, 2) + " V\n";
  out += "Battery1 filter alpha: " + String(BATTERY_FILTER_ALPHA, 2) + "\n";
  out += "Battery2 ADC pin: GPIO" + String(BATTERY2_ADC_PIN) + "\n";
  out += "Battery2 low relay pin: GPIO" + String(LOW_BATTERY2_RELAY_PIN) + "\n";
  out += "Battery2 low threshold: " + String(BATTERY2_LOW_THRESHOLD_V, 2) + " V\n";
  out += "Battery2 low release: " + String(BATTERY2_LOW_RELEASE_V, 2) + " V\n";
  out += "Battery2 filter alpha: " + String(BATTERY2_FILTER_ALPHA, 2) + "\n";
  out += "CAN compass started: " + String(canCompassStarted ? "YES" : "NO") + "\n";
  out += "CAN RX/TX frames: " + String(canRxFrames) + "/" + String(canTxFrames) + "\n";
  out += "CAN allocator req/resp: " + String(canAllocReqFrames) + "/" + String(canAllocRespFrames) + "\n";
  out += "Battery percent range: " + String(BATTERY_PERCENT_MIN_V, 2) + ".." + String(BATTERY_PERCENT_MAX_V, 2) + " V\n";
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

  server.sendHeader("Location", "/advanced_settings", true);
  server.send(302, "text/plain", "battery calibration saved");
}

void handleLogs() {
  server.send(200, "text/plain; charset=utf-8", getLogText());
}

void handleClearLogs() {
  logBuffer = "";
  appendLogLine("Лог очищено з web");
  server.sendHeader("Location", "/advanced_settings", true);
  server.send(302, "text/plain", "logs cleared");
}

void sendNoStoreHtml(const String &payload) {
  server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
  server.sendHeader("Pragma", "no-cache");
  server.sendHeader("Expires", "0");
  server.sendHeader("Connection", "close");
  server.send(200, "text/html; charset=utf-8", payload);
}

void handleRoot() {
  sendNoStoreHtml(htmlPage(false));
}

void handleAdvancedSettings() {
  sendNoStoreHtml(htmlPage(true));
}


void handleRemoteTx12() {
  if (server.hasArg("en")) {
    bool newEnabled = server.arg("en").toInt() != 0;
    if (newEnabled != remoteTx12Enabled) {
      remoteTx12Enabled = newEnabled;
      logf("REMOTE TX12 %s", remoteTx12Enabled ? "ON" : "OFF");
    }
    // Переключение режима Remote TX12 всегда переводит /webcontrol в безопасный ноль.
    resetWebControlState();
  }

  String j;
  j.reserve(220);
  j += "{";
  j += "\"remote_tx12_enabled\":" + String(remoteTx12Enabled ? "true" : "false") + ",";
  j += "\"web_control_enabled\":" + String(webControlEnabled ? "true" : "false") + ",";
  j += "\"source\":\"" + webControlSourceName() + "\",";
  j += "\"msg\":\"" + String(remoteTx12Enabled ? "TX12 bridge allowed" : "TX12 bridge blocked") + "\"";
  j += "}";
  sendNoStoreJson(200, j);
}

void handleWebControl() {
  bool isTx12 = false;
  if (server.hasArg("src")) {
    String src = server.arg("src");
    src.toLowerCase();
    isTx12 = (src == "tx12" || src == "remote" || src == "remote_tx12");
  }
  if (server.hasArg("tx12")) isTx12 = server.arg("tx12").toInt() != 0;

  // Remote TX12 принимает команды только после явного Remote TX12 ON.
  if (isTx12 && !remoteTx12Enabled) {
    if (webControlSourceTx12) resetWebControlState();
    String j;
    j.reserve(240);
    j += "{";
    j += "\"accepted\":false,";
    j += "\"reason\":\"remote_tx12_off\",";
    j += "\"remote_tx12_enabled\":false,";
    j += "\"enabled\":" + String(webControlEnabled ? "true" : "false") + ",";
    j += "\"alive\":" + String(webControlAlive() ? "true" : "false") + ",";
    j += "\"active\":" + String(webControlActive() ? "true" : "false") + ",";
    j += "\"source\":\"" + webControlSourceName() + "\"";
    j += "}";
    sendNoStoreJson(200, j);
    return;
  }

  // Когда Remote TX12 ON, локальный WEB-пульт не имеет права перебивать bridge.
  if (!isTx12 && remoteTx12Enabled) {
    String j;
    j.reserve(240);
    j += "{";
    j += "\"accepted\":false,";
    j += "\"reason\":\"remote_tx12_on_local_web_blocked\",";
    j += "\"remote_tx12_enabled\":true,";
    j += "\"enabled\":" + String(webControlEnabled ? "true" : "false") + ",";
    j += "\"alive\":" + String(webControlAlive() ? "true" : "false") + ",";
    j += "\"active\":" + String(webControlActive() ? "true" : "false") + ",";
    j += "\"source\":\"" + webControlSourceName() + "\"";
    j += "}";
    sendNoStoreJson(200, j);
    return;
  }

  if (server.hasArg("en")) {
    bool newEnabled = server.arg("en").toInt() != 0;
    if (newEnabled != webControlEnabled || webControlSourceTx12 != isTx12) {
      webControlEnabled = newEnabled;
      webControlSourceTx12 = isTx12 && newEnabled;
      logf("%s CONTROL %s", isTx12 ? "TX12" : "WEB", webControlEnabled ? "ON" : "OFF");
      if (!webControlEnabled) {
        webControlWasActive = false;
        webThrottle = 0.0f;
        webBrake = 0.0f;
        webSteer = 0.0f;
        webGear = 0;
        webArm = false;
        webStop = false;
        webIgnition = false;
        webStarter = false;
        webLight = false;
        webControlSourceTx12 = false;
      }
    }
  }

  if (webControlEnabled) {
    if (isTx12) webControlSourceTx12 = true;
    if (server.hasArg("steer")) webSteer = constrain(server.arg("steer").toFloat(), -1.0f, 1.0f);

    // Local WEB joystick sends thr=0..1 and brake=0..1 separately.
    // Remote TX12 / bridge may send:
    //   thr=-1..+1          signed normalized stick
    //   thr=988..2012      CRSF-like microseconds
    //   ch3/ch3_us=...     explicit CH3 microseconds
    // If Remote TX12 sends signed/CH3 throttle, that input has priority and a legacy brake=0/1
    // parameter is ignored so it cannot turn proportional braking into a two-position switch.
    bool hasThr = server.hasArg("thr") || server.hasArg("throttle") || server.hasArg("ch3") || server.hasArg("ch3_us");
    bool hasBrake = server.hasArg("brake");
    bool tx12ThrSplitUsed = false;
    float signedThr = 0.0f;

    if (hasThr) {
      String thrArg;
      bool thrIsUs = false;

      if (server.hasArg("ch3_us")) {
        thrArg = server.arg("ch3_us");
        thrIsUs = true;
      } else if (server.hasArg("ch3")) {
        thrArg = server.arg("ch3");
        thrIsUs = true;
      } else if (server.hasArg("throttle")) {
        thrArg = server.arg("throttle");
      } else {
        thrArg = server.arg("thr");
      }

      float rawThrArg = thrArg.toFloat();
      if (rawThrArg > 2.0f || rawThrArg < -2.0f) thrIsUs = true;

      if (thrIsUs) {
        signedThr = signedThrottleFromUs((int)(rawThrArg + 0.5f));
      } else {
        signedThr = constrain(rawThrArg, -1.0f, 1.0f);
      }

      if (isTx12) {
        splitSignedThrottleBrake(signedThr, webThrottle, webBrake);
        tx12ThrSplitUsed = true;
      } else if (signedThr >= 0.0f) {
        webThrottle = signedThr;
        if (!hasBrake) webBrake = 0.0f;
      } else {
        webThrottle = 0.0f;
        webBrake = -signedThr;
      }
    }

    if (hasBrake) {
      float rawBrake = constrain(server.arg("brake").toFloat(), 0.0f, 1.0f);
      if (!tx12ThrSplitUsed) {
        webBrake = rawBrake;
      }
    }

    if (server.hasArg("gear")) webGear = constrain(server.arg("gear").toInt(), -1, 1);
    if (server.hasArg("arm")) webArm = server.arg("arm").toInt() != 0;
    if (server.hasArg("stop")) webStop = server.arg("stop").toInt() != 0;
    if (server.hasArg("ign")) webIgnition = server.arg("ign").toInt() != 0;
    if (server.hasArg("starter")) webStarter = server.arg("starter").toInt() != 0;
    if (server.hasArg("light")) webLight = server.arg("light").toInt() != 0;
    webControlLastMs = millis();
  }

  String j;
  j.reserve(520);
  j += "{";
  j += "\"accepted\":true,";
  j += "\"remote_tx12_enabled\":" + String(remoteTx12Enabled ? "true" : "false") + ",";
  j += "\"enabled\":" + String(webControlEnabled ? "true" : "false") + ",";
  j += "\"alive\":" + String(webControlAlive() ? "true" : "false") + ",";
  j += "\"active\":" + String(webControlActive() ? "true" : "false") + ",";
  j += "\"source\":\"" + webControlSourceName() + "\",";
  j += "\"source_tx12\":" + String(webControlSourceTx12 ? "true" : "false") + ",";
  j += "\"age_ms\":" + String(webControlLastMs ? (millis() - webControlLastMs) : 999999UL) + ",";
  j += "\"steer\":" + jsonNum(webSteer, 3) + ",";
  j += "\"thr\":" + jsonNum(webThrottle, 3) + ",";
  j += "\"brake\":" + jsonNum(webBrake, 3) + ",";
  j += "\"brake_servo_us\":" + String(currentServoBrakeUs) + ",";
  j += "\"gear\":" + String(webGear) + ",";
  j += "\"arm\":" + String(webArm ? "true" : "false") + ",";
  j += "\"stop\":" + String(webStop ? "true" : "false") + ",";
  j += "\"ign\":" + String(webIgnition ? "true" : "false") + ",";
  j += "\"starter\":" + String(webStarter ? "true" : "false") + ",";
  j += "\"light\":" + String(webLight ? "true" : "false");
  j += "}";
  sendNoStoreJson(200, j);
}

void handleStatus() {
  String payload = statusJson();
  sendNoStoreJson(200, payload);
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
  server.sendHeader("Location", "/advanced_settings", true);
  server.send(302, "text/plain", "saved");
}

void handleReset() {
  setDefaults();
  saveSettings();
  appendLogLine("Settings reset to defaults");
  server.sendHeader("Location", "/advanced_settings", true);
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
// DEBUG_SERIAL_OFF:       Serial.println("OTA begin failed");
      appendLogLine("OTA begin failed");
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    markMainLoopAlive();
    feedMainWdt();
    if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
// DEBUG_SERIAL_OFF:       Serial.println("OTA write failed");
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    markMainLoopAlive();
    feedMainWdt();
    if (Update.end(true)) {
// DEBUG_SERIAL_OFF:       Serial.printf("OTA OK, size: %u\n", upload.totalSize);
      logf("OTA OK size=%u", upload.totalSize);
    } else {
// DEBUG_SERIAL_OFF:       Serial.println("OTA end failed");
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

void handleEspReboot() {
  markMainLoopAlive();
  feedMainWdt();
  appendLogLine("ESP reboot requested from /advanced_settings");
  server.sendHeader("Connection", "close");
  server.send(200, "text/plain; charset=utf-8", "ESP32 перезавантажується...");
  delay(300);
  ESP.restart();
}

void handleCompanionReboot() {
  bool ok = startCompanionReboot();
  String j = "{";
  j += "\"ok\":" + String(ok ? "true" : "false") + ",";
  j += "\"active\":" + String(companionRebootActive ? "true" : "false") + ",";
  j += "\"stage\":" + String(companionRebootStage) + ",";
  j += "\"message\":\"";
  j += ok ? "Companion reboot sequence started" : "Companion reboot sequence already active";
  j += "\"}";
  sendNoStoreJson(ok ? 200 : 409, j);
}

void handleNotFound() {
  server.send(404, "text/plain; charset=utf-8", "404 Not Found");
}

bool connectToMikrotikSta() {
  wifiStaConnected = false;
  wifiFallbackApActive = false;

  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);

  bool configOk = WiFi.config(staIP, staGateway, networkMask, staDns);
  logf("WiFi STA config: %s, IP=%s, GW=%s",
       configOk ? "OK" : "FAIL",
       staIP.toString().c_str(),
       staGateway.toString().c_str());

// DEBUG_SERIAL_OFF:   Serial.printf("WiFi STA: connecting to %s, timeout=%lu ms\n",
// DEBUG_SERIAL_OFF:                 STA_SSID,
// DEBUG_SERIAL_OFF:                 (unsigned long)STA_CONNECT_TIMEOUT_MS);
  appendLogLine("WiFi STA connecting to " + String(STA_SSID));

  WiFi.begin(STA_SSID, STA_PASS);

  uint32_t startedMs = millis();
  uint32_t lastPrintMs = 0;

  while (WiFi.status() != WL_CONNECTED &&
         (uint32_t)(millis() - startedMs) < STA_CONNECT_TIMEOUT_MS) {
    markMainLoopAlive();
    feedMainWdt();

    // CAN уже запущен до setupWeb(). Нельзя оставлять DroneCAN allocator
    // без обслуживания во время подключения к Wi-Fi: компас пропускает
    // обмен выдачи Node ID и остаётся anonymous node src=0.
    updateCanCompass();

    // Остальные уже инициализированные входы также продолжаем обслуживать.
    crsf.update();
    updateGps();
    updateMpu6050();

    uint32_t elapsed = millis() - startedMs;
    if (elapsed - lastPrintMs >= 5000UL) {
      lastPrintMs = elapsed;
// DEBUG_SERIAL_OFF:       Serial.printf("WiFi STA: waiting... %lu/60 s, status=%d\n",
// DEBUG_SERIAL_OFF:                     (unsigned long)(elapsed / 1000UL),
// DEBUG_SERIAL_OFF:                     (int)WiFi.status());
    }

    delay(5);
  }

  // Дочитать кадры, накопившиеся непосредственно в момент подключения.
  for (uint8_t i = 0; i < 10; i++) {
    markMainLoopAlive();
    feedMainWdt();
    updateCanCompass();
    delay(2);
  }

  if (WiFi.status() == WL_CONNECTED) {
    wifiStaConnected = true;
    String ip = WiFi.localIP().toString();
    String gw = WiFi.gatewayIP().toString();
// DEBUG_SERIAL_OFF:     Serial.printf("WiFi STA connected: SSID=%s IP=%s GW=%s RSSI=%d dBm\n",
// DEBUG_SERIAL_OFF:                   STA_SSID, ip.c_str(), gw.c_str(), WiFi.RSSI());
    appendLogLine("WiFi STA connected: " + ip + " RSSI=" + String(WiFi.RSSI()));
    return true;
  }

// DEBUG_SERIAL_OFF:   Serial.printf("WiFi STA timeout after %lu ms, status=%d\n",
// DEBUG_SERIAL_OFF:                 (unsigned long)STA_CONNECT_TIMEOUT_MS,
// DEBUG_SERIAL_OFF:                 (int)WiFi.status());
  appendLogLine("WiFi STA timeout; switching to fallback AP");

  WiFi.disconnect(true, false);
  delay(150);
  WiFi.mode(WIFI_OFF);
  delay(150);
  return false;
}

bool startFallbackAp() {
  wifiStaConnected = false;
  wifiFallbackApActive = false;

  WiFi.disconnect(true, false);
  delay(100);
  WiFi.mode(WIFI_OFF);
  delay(100);

  WiFi.mode(WIFI_AP);

  bool configOk = WiFi.softAPConfig(
      fallbackApIP,
      fallbackApIP,
      networkMask
  );

  bool apOk = WiFi.softAP(AP_SSID, AP_PASS);

  wifiFallbackApActive = apOk;

  String ip = WiFi.softAPIP().toString();
// DEBUG_SERIAL_OFF:   Serial.printf("Fallback AP: SSID=%s IP=%s config=%s start=%s\n",
// DEBUG_SERIAL_OFF:                 AP_SSID,
// DEBUG_SERIAL_OFF:                 ip.c_str(),
// DEBUG_SERIAL_OFF:                 configOk ? "OK" : "FAIL",
// DEBUG_SERIAL_OFF:                 apOk ? "OK" : "FAIL");

  appendLogLine("Fallback AP started: " + ip);

  return apOk;
}

void registerWebRoutes() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/advanced_settings", HTTP_GET, handleAdvancedSettings);
  server.on("/advansed_settings", HTTP_GET, []() {
    server.sendHeader("Location", "/advanced_settings", true);
    server.send(301, "text/plain; charset=utf-8", "Moved to /advanced_settings");
  });
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/gps.json", HTTP_GET, handleGpsJson);
  server.on("/return_path.json", HTTP_GET, handleReturnPathJson);
  server.on("/auto_return_set", HTTP_GET, handleAutoReturnSet);
  server.on("/auto_return_status", HTTP_GET, handleAutoReturnStatus);
  server.on("/auto_return_config", HTTP_GET, handleAutoReturnConfig);
  server.on("/auto_return_config", HTTP_POST, handleAutoReturnConfig);
  server.on("/map", HTTP_GET, handleMapPage);
  server.on("/mp", HTTP_GET, handleMissionPlannerPage);
  server.on("/video", HTTP_GET, handleVideoOverlayPage);
  server.on("/mission/save", HTTP_POST, handleMissionSave);
  server.on("/mission/load", HTTP_GET, handleMissionLoad);
  server.on("/mission/delete", HTTP_POST, handleMissionDelete);
  server.on("/mission/run_start", HTTP_POST, handleMissionRunStart);
  server.on("/mission/run_pause", HTTP_POST, handleMissionRunPause);
  server.on("/mission/run_stop", HTTP_POST, handleMissionRunStop);
  server.on("/mission/config", HTTP_POST, handleMissionConfig);
  server.on("/webcontrol", HTTP_GET, handleWebControl);
  server.on("/remote_tx12", HTTP_GET, handleRemoteTx12);
  server.on("/companion_reboot", HTTP_POST, handleCompanionReboot);
  server.on("/esp_reboot", HTTP_POST, handleEspReboot);
  server.on("/logs", HTTP_GET, handleLogs);
  server.on("/clear_logs", HTTP_GET, handleClearLogs);
  server.on("/battery_cal", HTTP_POST, handleBatteryCalSave);
  server.on("/mpu_cal", HTTP_POST, handleMpuCalibrate);
  server.on("/compass_cal_start", HTTP_POST, handleCompassCalStart);
  server.on("/compass_cal_save", HTTP_POST, handleCompassCalSave);
  server.on("/compass_cal_reset", HTTP_POST, handleCompassCalReset);
  server.on("/compass_heading_set", HTTP_POST, handleCompassHeadingSet);
  server.on("/compass_orientation_set", HTTP_POST, handleCompassOrientationSet);
  server.on("/export_settings", HTTP_GET, handleExportSettings);
  server.on("/import_settings", HTTP_POST, handleImportSettingsFinish, handleImportSettingsUpload);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/reset", HTTP_GET, handleReset);
  server.on("/update", HTTP_POST, handleUpdateFinish, handleUpdateUpload);
  server.onNotFound(handleNotFound);
}

void setupWeb() {
  bool staOk = connectToMikrotikSta();
  if (!staOk) {
    startFallbackAp();
  }

  registerWebRoutes();
  server.begin();

  if (wifiStaConnected) {
    appendLogLine("Web server started in STA mode on 192.168.4.21");
  } else if (wifiFallbackApActive) {
    appendLogLine("Web server started in fallback AP mode on 192.168.4.22");
  } else {
    appendLogLine("Web server started, but WiFi interface failed");
  }
}

// ===================== SETUP / LOOP =====================


bool companionPulseStarted = false;
bool companionPulseFinished = false;
uint32_t companionPulseStartMs = 0;

// Manual companion reboot sequence from /advanced_settings:
// press P_ON for 5 s -> release for 3 s -> press P_ON for 1 s -> release.
bool companionRebootActive = false;
uint8_t companionRebootStage = 0;
uint32_t companionRebootStageStartMs = 0;

void companionRelayPress(bool press) {
  digitalWrite(COMPANION_RELAY_PIN, press ? LOW : HIGH);  // active LOW: LOW = press P_ON
}

const char *companionRebootStageName() {
  switch (companionRebootStage) {
    case 1: return "hold 5s";
    case 2: return "release 3s";
    case 3: return "final press 1s";
    default: return "idle";
  }
}

uint32_t companionRebootStageDurationMs(uint8_t stage) {
  switch (stage) {
    case 1: return COMPANION_REBOOT_HOLD_MS;
    case 2: return COMPANION_REBOOT_RELEASE_MS;
    case 3: return COMPANION_REBOOT_FINAL_PULSE_MS;
    default: return 0;
  }
}

uint32_t companionRebootStageLeftMs(uint32_t now) {
  if (!companionRebootActive) return 0;
  uint32_t dur = companionRebootStageDurationMs(companionRebootStage);
  uint32_t elapsed = now - companionRebootStageStartMs;
  return elapsed >= dur ? 0 : (dur - elapsed);
}

bool startCompanionReboot() {
  if (companionRebootActive) return false;

  // Скасовуємо автоматичний стартовий імпульс, щоб він не втрутився у ручну послідовність.
  companionPulseStarted = true;
  companionPulseFinished = true;

  companionRebootActive = true;
  companionRebootStage = 1;
  companionRebootStageStartMs = millis();
  companionRelayPress(true);
  logf("COMPANION: manual reboot start, stage 1 hold 5s");
  return true;
}

void finishCompanionReboot() {
  companionRelayPress(false);
  companionRebootActive = false;
  companionRebootStage = 0;
  companionRebootStageStartMs = millis();
  logf("COMPANION: manual reboot sequence finished");
}

void setupCompanionRelay() {
  pinMode(COMPANION_RELAY_PIN, OUTPUT);
  companionRelayPress(false);
  companionPulseStarted = false;
  companionPulseFinished = false;
  companionPulseStartMs = 0;
  companionRebootActive = false;
  companionRebootStage = 0;
  companionRebootStageStartMs = 0;
}

void updateCompanionRelay() {
  uint32_t now = millis();

  if (companionRebootActive) {
    uint32_t elapsed = now - companionRebootStageStartMs;

    if (companionRebootStage == 1 && elapsed >= COMPANION_REBOOT_HOLD_MS) {
      companionRebootStage = 2;
      companionRebootStageStartMs = now;
      companionRelayPress(false);
      logf("COMPANION: manual reboot stage 2 release 3s");
    } else if (companionRebootStage == 2 && elapsed >= COMPANION_REBOOT_RELEASE_MS) {
      companionRebootStage = 3;
      companionRebootStageStartMs = now;
      companionRelayPress(true);
      logf("COMPANION: manual reboot stage 3 final press 1s");
    } else if (companionRebootStage == 3 && elapsed >= COMPANION_REBOOT_FINAL_PULSE_MS) {
      finishCompanionReboot();
    }

    return;
  }

  if (!companionPulseStarted && now >= COMPANION_START_DELAY_MS) {
    companionPulseStarted = true;
    companionPulseStartMs = now;
    companionRelayPress(true);
    logf("COMPANION: P_ON relay pulse start");
  }

  if (companionPulseStarted && !companionPulseFinished &&
      (uint32_t)(now - companionPulseStartMs) >= COMPANION_PULSE_MS) {
    companionPulseFinished = true;
    companionRelayPress(false);
    logf("COMPANION: P_ON relay pulse end");
  }
}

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

// DEBUG_SERIAL_OFF:   Serial.printf("RMT servo throttle: %s\n", servoRmtOkThrottle ? "OK" : "FAIL");
// DEBUG_SERIAL_OFF:   Serial.printf("RMT servo brake   : %s\n", servoRmtOkBrake ? "OK" : "FAIL");
// DEBUG_SERIAL_OFF:   Serial.printf("RMT servo gear    : %s\n", servoRmtOkGear ? "OK" : "FAIL");
// DEBUG_SERIAL_OFF:   Serial.printf("RMT BTS RPWM      : %s\n", btsRmtOkRpwm ? "OK" : "FAIL");
// DEBUG_SERIAL_OFF:   Serial.printf("RMT BTS LPWM      : %s\n", btsRmtOkLpwm ? "OK" : "FAIL");
  logf("RMT init servo T/B/G=%d/%d/%d BTS R/L=%d/%d", servoRmtOkThrottle, servoRmtOkBrake, servoRmtOkGear, btsRmtOkRpwm, btsRmtOkLpwm);

  applyFailsafeOutputs();
}

void setupPins() {
  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(STATUS_LED_PIN, LOW);

  // Повторно фіксуємо companion relay OFF після загального setupPins().
  pinMode(COMPANION_RELAY_PIN, OUTPUT);
  companionRelayPress(false);

  pinMode(RELAY_IGNITION_PIN, OUTPUT);
  pinMode(RELAY_STARTER_PIN, OUTPUT);
  pinMode(RELAY_LIGHT_PIN, OUTPUT);
#if LOW_BATTERY_RELAY_PIN >= 0
  pinMode(LOW_BATTERY_RELAY_PIN, OUTPUT);
#endif
#if LOW_BATTERY2_RELAY_PIN >= 0
  pinMode(LOW_BATTERY2_RELAY_PIN, OUTPUT);
#endif
  setLowBatteryRelay(false);
  setLowBattery2Relay(false);
  allRelaysOff();

  pinMode(STEER_HALL_PIN, INPUT);
  pinMode(BATTERY_ADC_PIN, INPUT);
  pinMode(BATTERY2_ADC_PIN, INPUT);
#if defined(ADC_11db)
  analogSetPinAttenuation(BATTERY_ADC_PIN, ADC_11db);
  analogSetPinAttenuation(BATTERY2_ADC_PIN, ADC_11db);
#endif
#if SPEED_SENSOR_ENABLED
  pinMode(SPEED_HALL_PIN, INPUT); // GPIO35 не має внутрішньої підтяжки
  attachInterrupt(digitalPinToInterrupt(SPEED_HALL_PIN), speedISR, RISING);
#endif
}

void setup() {
// DEBUG_SERIAL_OFF:   Serial.begin(115200);
  setupCompanionRelay();  // якнайраніше відпускаємо active LOW реле
  delay(300);
  bootMs = millis();
  logBuffer.reserve(LOG_BUFFER_SIZE + 256);
  initRtcSnapshotOnBoot();
  lastResetReasonText = resetReasonToString(esp_reset_reason());
  appendLogLine("BOOT reason=" + lastResetReasonText);
  appendLogLine(getRtcSnapshotText());

// DEBUG_SERIAL_OFF:   Serial.println();
// DEBUG_SERIAL_OFF:   Serial.println("================================");
// DEBUG_SERIAL_OFF:   Serial.print(FW_NAME); Serial.print(" "); Serial.println(FW_VERSION);
// DEBUG_SERIAL_OFF:   Serial.print("Build: "); Serial.print(FW_BUILD_DATE); Serial.print(" "); Serial.println(FW_BUILD_TIME);
// DEBUG_SERIAL_OFF:   Serial.printf("ESP32 Arduino core: %d.%d.%d\n",
// DEBUG_SERIAL_OFF:                 ESP_ARDUINO_VERSION_MAJOR,
// DEBUG_SERIAL_OFF:                 ESP_ARDUINO_VERSION_MINOR,
// DEBUG_SERIAL_OFF:                 ESP_ARDUINO_VERSION_PATCH);
// DEBUG_SERIAL_OFF:   Serial.printf("CRSF RX/TX: GPIO%d / GPIO%d\n", CRSF_RX_PIN, CRSF_TX_PIN);

  setupMainWdt();
  setupHeartbeatTimer();
  loadSettings();
  loadOdometer();
  loadBatteryCalibration();
  loadMpuCalibration();
  loadCompassCalibration();
  appendLogLine("Settings loaded");
  logf("Battery calibration factor=%.5f", batteryCalFactor);
  logf("MPU attitude offsets: pitch=%.2f roll=%.2f", mpuPitchOffsetDeg, mpuRollOffsetDeg);
  logf("Compass cal: off=%.5f/%.5f/%.5f scale=%.3f/%.3f/%.3f hdgOff=%.1f", compassOffsetX, compassOffsetY, compassOffsetZ, compassScaleX, compassScaleY, compassScaleZ, compassHeadingOffsetDeg);
  setupPins();
  appendLogLine("Pins configured");
  setupPwm();
  appendLogLine("PWM/RMT initialized");
  crsf.begin();
  appendLogLine("CRSF UART started");
  setupCanCompass();
  appendLogLine("CAN compass setup called");
  setupMpu6050();
  appendLogLine("MPU6050 setup called");
  setupAds1015Fuel();
  appendLogLine("ADS1015 fuel setup called");
  setupGps();
  appendLogLine("GPS setup called");
  setupMissionStorage();
  appendLogLine("Mission storage setup called");
  setupWeb();

  lastSpeedCalcMs = millis();

  if (wifiStaConnected) {
// DEBUG_SERIAL_OFF:     Serial.println("Network mode: STA");
// DEBUG_SERIAL_OFF:     Serial.println("SSID: qc");
// DEBUG_SERIAL_OFF:     Serial.println("ESP32 IP: 192.168.4.21");
// DEBUG_SERIAL_OFF:     Serial.println("Open: http://192.168.4.21/");
// DEBUG_SERIAL_OFF:     Serial.println("Mission Planner: http://192.168.4.21/mp");
  } else if (wifiFallbackApActive) {
// DEBUG_SERIAL_OFF:     Serial.println("Network mode: fallback AP");
// DEBUG_SERIAL_OFF:     Serial.println("AP SSID: QuadRC");
// DEBUG_SERIAL_OFF:     Serial.println("ESP32 AP IP: 192.168.4.22");
// DEBUG_SERIAL_OFF:     Serial.println("Open: http://192.168.4.22/");
// DEBUG_SERIAL_OFF:     Serial.println("Mission Planner: http://192.168.4.22/mp");
  } else {
// DEBUG_SERIAL_OFF:     Serial.println("Network mode: FAILED");
  }
// DEBUG_SERIAL_OFF:   Serial.println("================================");
  logf("Boot complete. Reset=%s, SpeedSensor=%s, Bat1ADC=GPIO%d, Bat1Relay=%d, Bat2ADC=GPIO%d, Bat2Relay=GPIO%d, ADS1015=0x%02X, FuelPullup=%.0f, FuelOpen>%.0f, FuelShort<%.1f, BatCal=%.5f", lastResetReasonText.c_str(), SPEED_SENSOR_ENABLED ? "EN" : "DIS", BATTERY_ADC_PIN, LOW_BATTERY_RELAY_PIN, BATTERY2_ADC_PIN, LOW_BATTERY2_RELAY_PIN, ADS1015_ADDR, FUEL_PULLUP_OHM, FUEL_SENSOR_OPEN_OHM, FUEL_SENSOR_SHORT_OHM, batteryCalFactor);
}

void loop() {
  markMainLoopAlive();
  feedMainWdt();
  updateCompanionRelay();
  server.handleClient();
  feedMainWdt();

  crsf.update();
  updateSpeedometer();
  updateBatteryMonitor();
  updateFuelMonitor();
  updateCanCompass();
  updateMpu6050();
  updateGps();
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
