/*
 * EGB 4143 Project - Smart Environmental Monitor (ESP32-C3, ESP-IDF, FreeRTOS, ESP RainMaker)
 *
 * Hardware (default pins, change below):
 *   DHT11 data  -> GPIO4
 *   Fan / LED   -> GPIO5   (LED or relay module = "Fan")
 *   Buzzer      -> GPIO6   (active buzzer)
 *   Wi-Fi LED   -> GPIO7
 *   Button      -> GPIO9   (BOOT button on most ESP32-C3 dev boards)
 *                 short press  = re-handshake Wi-Fi/cloud
 *                 hold >= 3 s  = erase Wi-Fi credentials (re-provision)
 *
 * FreeRTOS tasks (no blocking delays - everything waits on events/queues/notifications):
 *   Task 1 sensor_task   : woken by a software timer, reads DHT11
 *   Task 2 cloud_task    : pushes readings to RainMaker
 *   Task 3 notify_task   : threshold check -> push notification (esp_rmaker_raise_alert)
 *   Task 4 control_task  : applies commands from app / Alexa / Google (fan, buzzer)
 *   Task 5 ota           : RainMaker OTA service + OTA event handler (below)
 *   + net_task           : event-driven Wi-Fi recovery, button_task: reset button
 */
#include <string.h>
#include <inttypes.h>
#include <stdbool.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"
#include "freertos/timers.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "driver/gpio.h"

#include <esp_rmaker_core.h>
#include <esp_rmaker_common_events.h>
#include <esp_rmaker_standard_types.h>
#include <esp_rmaker_standard_params.h>
#include <esp_rmaker_standard_devices.h>
#include <esp_rmaker_time_sync.h>
#include <esp_rmaker_ota.h>
#include <esp_rmaker_utils.h>
#include <esp_rmaker_console.h>
#include <app_network.h>
#include <app_insights.h>

/* Set to 0 when your DHT11 is wired. 1 = fake data so you can test cloud/app/voice first. */
#define SIMULATE_SENSOR   0
#if !SIMULATE_SENSOR
#include "dht.h"
#endif

#define PIN_DHT      GPIO_NUM_4
#define PIN_FAN      GPIO_NUM_5
#define PIN_BUZZER   GPIO_NUM_6
#define PIN_WIFI_LED GPIO_NUM_7
#define PIN_BUTTON   GPIO_NUM_9

#define SAMPLE_PERIOD_MS     5000
#define CLOUD_REPORT_PERIOD_MS 30000
#define HISTORY_REPORT_PERIOD_MS 300000
#define ALERT_COOLDOWN_MS    60000
#define ALERT_RETRY_MS       15000
#define LONG_PRESS_MS        3000
#define DEFAULT_THRESHOLD_C  35

static const char *TAG = "env_monitor";

/* ---------- shared types ---------- */
typedef struct { float temp; float hum; } sensor_msg_t;
typedef enum { CMD_FAN, CMD_ALARM } cmd_type_t;
typedef struct { cmd_type_t type; bool on; } ctrl_msg_t;

#define NET_UP    BIT0
#define NET_DOWN  BIT1
#define NET_KICK  BIT2
#define MQTT_READY BIT3

static QueueHandle_t s_q_cloud, s_q_notify, s_q_ctrl, s_q_btn;
static EventGroupHandle_t s_net_evt;
static TaskHandle_t s_sensor_task;
static volatile int s_threshold = DEFAULT_THRESHOLD_C;

static esp_rmaker_device_t *s_sensor_dev, *s_fan_dev;
static esp_rmaker_param_t *s_temp_param, *s_hum_param, *s_thr_param, *s_fan_param;

/* ---------- Task 1: sensor ---------- */
static void sample_timer_cb(TimerHandle_t t) { xTaskNotifyGive(s_sensor_task); }

static void sensor_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);   /* blocks until timer fires */
        sensor_msg_t m = {0};
#if SIMULATE_SENSOR
        static float t = 28.0f; static int dir = 1;
        t += dir * 1.5f; if (t > 42) dir = -1; if (t < 26) dir = 1;
        m.temp = t; m.hum = 60.0f;
#else
        float h = 0, tc = 0;
        esp_err_t err = dht_read_float_data(DHT_TYPE_DHT11, PIN_DHT, &h, &tc);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "DHT11 read failed (%s); check sensor power, GPIO%d wiring, and pull-up",
                     esp_err_to_name(err), PIN_DHT);
            continue;
        }
        m.temp = tc; m.hum = h;
#endif
        ESP_LOGI(TAG, "Temp %.1f C  Hum %.1f %%", m.temp, m.hum);
        xQueueOverwrite(s_q_cloud, &m);
        xQueueSend(s_q_notify, &m, 0);
    }
}

/* ---------- Task 2: cloud ---------- */
static void report_sensor_history(const esp_rmaker_param_t *param, float value, int timestamp)
{
    esp_err_t err = esp_rmaker_param_report_simple_ts_data(param, esp_rmaker_float(value),
                                                           timestamp, 0);
    const char *name = esp_rmaker_param_get_name(param);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "History publish accepted for %s at %d: %.1f", name, timestamp, value);
    } else {
        ESP_LOGW(TAG, "History publish failed for %s at %d: %s", name, timestamp,
                 esp_err_to_name(err));
    }
}

static void cloud_task(void *arg)
{
    sensor_msg_t m;
    int64_t next_report_ms = 0;
    int64_t next_history_ms = esp_timer_get_time() / 1000 + HISTORY_REPORT_PERIOD_MS;
    for (;;) {
        if (xQueueReceive(s_q_cloud, &m, portMAX_DELAY) != pdTRUE) continue;

        int64_t now = esp_timer_get_time() / 1000;
        if (!(xEventGroupGetBits(s_net_evt) & MQTT_READY) ||
            esp_rmaker_get_state() != ESP_RMAKER_STATE_STARTED) {
            continue;
        }
        if (now >= next_history_ms && esp_rmaker_time_check()) {
            int timestamp = (int)time(NULL);
            next_history_ms = now + HISTORY_REPORT_PERIOD_MS;
            report_sensor_history(s_temp_param, m.temp, timestamp);
            report_sensor_history(s_hum_param, m.hum, timestamp);
        }
        if (now < next_report_ms) continue;

        next_report_ms = now + CLOUD_REPORT_PERIOD_MS;

        esp_err_t err = esp_rmaker_param_update(s_temp_param, esp_rmaker_float(m.temp));
        if (err == ESP_OK) {
            err = esp_rmaker_param_update(s_hum_param, esp_rmaker_float(m.hum));
        }
        if (err == ESP_OK) {
            err = esp_rmaker_report_updated_params();
        }
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Sensor parameter report request failed: %s", esp_err_to_name(err));
        }
    }
}

/* ---------- Task 3: push notification ---------- */
static void notify_task(void *arg)
{
    sensor_msg_t m;
    int64_t next_alert_attempt_ms = 0;
    bool alarm_on = false;
    for (;;) {
        if (xQueueReceive(s_q_notify, &m, portMAX_DELAY) != pdTRUE) continue;
        int thr = s_threshold;
        int64_t now = esp_timer_get_time() / 1000;

        if (m.temp > thr) {
            if (!alarm_on) {
                alarm_on = true;
                ctrl_msg_t c = { CMD_ALARM, true };       /* local buzzer works even offline */
                xQueueSend(s_q_ctrl, &c, 0);
            }
            if (now >= next_alert_attempt_ms &&
                (xEventGroupGetBits(s_net_evt) & MQTT_READY) &&
                esp_rmaker_get_state() == ESP_RMAKER_STATE_STARTED) {
                char msg[96];
                snprintf(msg, sizeof(msg), "Warning! High Temperature Detected: %.0f°C", m.temp);
                esp_err_t err = esp_rmaker_raise_alert(msg);
                int64_t completed_ms = esp_timer_get_time() / 1000;
                if (err == ESP_OK) {
                    next_alert_attempt_ms = completed_ms + ALERT_COOLDOWN_MS;
                    ESP_LOGI(TAG, "Alert publish accepted: %s", msg);
                } else {
                    next_alert_attempt_ms = completed_ms + ALERT_RETRY_MS;
                    ESP_LOGW(TAG, "Alert publish failed: %s, retry in at least %d s",
                             esp_err_to_name(err), ALERT_RETRY_MS / 1000);
                }
            }
        } else if (alarm_on && m.temp < (thr - 1)) {      /* 1 degree hysteresis */
            alarm_on = false;
            ctrl_msg_t c = { CMD_ALARM, false };
            xQueueSend(s_q_ctrl, &c, 0);
        }
    }
}

/* ---------- Task 4: control (app + voice commands land here) ---------- */
static void control_task(void *arg)
{
    ctrl_msg_t c;
    for (;;) {
        if (xQueueReceive(s_q_ctrl, &c, portMAX_DELAY) == pdTRUE) {
            if (c.type == CMD_FAN)   gpio_set_level(PIN_FAN, c.on);
            if (c.type == CMD_ALARM) gpio_set_level(PIN_BUZZER, c.on);
        }
    }
}

/* RainMaker write callback: called for app, Alexa and Google Assistant commands */
static esp_err_t write_cb(const esp_rmaker_device_t *device, const esp_rmaker_param_t *param,
                          const esp_rmaker_param_val_t val, void *priv, esp_rmaker_write_ctx_t *ctx)
{
    const char *pname = esp_rmaker_param_get_name(param);
    if (strcmp(pname, ESP_RMAKER_DEF_POWER_NAME) == 0) {
        ctrl_msg_t c = { CMD_FAN, val.val.b };
        xQueueSend(s_q_ctrl, &c, 0);
        ESP_LOGI(TAG, "Fan -> %s", val.val.b ? "ON" : "OFF");
    } else if (strcmp(pname, "Threshold") == 0) {
        s_threshold = val.val.i;
        ESP_LOGI(TAG, "Threshold -> %d", val.val.i);
    }
    esp_rmaker_param_update_and_report(param, val);
    return ESP_OK;
}

/* ---------- Wi-Fi recovery (event-driven, non-blocking) ---------- */
static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == RMAKER_MQTT_EVENT_CONNECTED) {
        xEventGroupSetBits(s_net_evt, MQTT_READY);
    } else if (id == RMAKER_MQTT_EVENT_DISCONNECTED) {
        xEventGroupClearBits(s_net_evt, MQTT_READY);
    }
}

static void net_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *event = data;
        xEventGroupClearBits(s_net_evt, NET_UP | MQTT_READY);
        xEventGroupSetBits(s_net_evt, NET_DOWN);
        gpio_set_level(PIN_WIFI_LED, 0);
        ESP_LOGW(TAG, "Wi-Fi disconnected (reason=%d); app_network will retry",
                 event ? event->reason : -1);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupClearBits(s_net_evt, NET_DOWN);
        xEventGroupSetBits(s_net_evt, NET_UP);
        gpio_set_level(PIN_WIFI_LED, 1);
        ESP_LOGI(TAG, "Wi-Fi up, cloud handshake resumes");
    }
}

static void net_task(void *arg)
{
    for (;;) {
        EventBits_t b = xEventGroupWaitBits(s_net_evt, NET_DOWN | NET_KICK, pdFALSE, pdFALSE, portMAX_DELAY);
        if (b & NET_KICK) {                         /* button short press: force re-handshake */
            xEventGroupClearBits(s_net_evt, NET_KICK);
            ESP_LOGW(TAG, "Manual re-handshake");
            esp_err_t err = esp_wifi_disconnect();
            if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_CONNECT) {
                ESP_LOGW(TAG, "Wi-Fi disconnect request failed: %s", esp_err_to_name(err));
            }
        }
        if (xEventGroupGetBits(s_net_evt) & NET_DOWN) {
            /* app_network reconnects on each disconnect; wait for its got-IP event. */
            xEventGroupWaitBits(s_net_evt, NET_UP, pdFALSE, pdFALSE, portMAX_DELAY);
        }
    }
}

/* ---------- Reset / re-handshake button ---------- */
static void IRAM_ATTR button_isr(void *arg)
{
    int64_t t = esp_timer_get_time();
    int level = gpio_get_level(PIN_BUTTON);
    BaseType_t hp = pdFALSE;
    struct { int64_t t; int level; } e = { t, level };
    xQueueSendFromISR(s_q_btn, &e, &hp);
    if (hp) portYIELD_FROM_ISR();
}

static void button_task(void *arg)
{
    struct { int64_t t; int level; } e;
    int64_t pressed_at = 0;
    for (;;) {
        if (xQueueReceive(s_q_btn, &e, portMAX_DELAY) != pdTRUE) continue;
        if (e.level == 0) {
            pressed_at = e.t;
        } else if (pressed_at) {
            int64_t held = (e.t - pressed_at) / 1000;
            pressed_at = 0;
            if (held < 50) continue;                /* debounce */
            if (held >= LONG_PRESS_MS) {
                ESP_LOGW(TAG, "Long press: erasing Wi-Fi credentials");
                esp_rmaker_wifi_reset(2, 2);
            } else {
                xEventGroupSetBits(s_net_evt, NET_KICK);
            }
        }
    }
}

/* ---------- Task 5: OTA events ---------- */
static void ota_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    switch (id) {
    case RMAKER_OTA_EVENT_STARTING:    ESP_LOGI(TAG, "OTA starting"); break;
    case RMAKER_OTA_EVENT_SUCCESSFUL:  ESP_LOGI(TAG, "OTA done, rebooting"); break;
    case RMAKER_OTA_EVENT_FAILED:      ESP_LOGE(TAG, "OTA failed"); break;
    default: ESP_LOGI(TAG, "OTA event %" PRId32, id);
    }
}

/* ---------- GPIO ---------- */
static void gpio_setup(void)
{
    gpio_config_t out = {
        .pin_bit_mask = (1ULL << PIN_FAN) | (1ULL << PIN_BUZZER) | (1ULL << PIN_WIFI_LED),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&out);
    gpio_set_level(PIN_FAN, 0); gpio_set_level(PIN_BUZZER, 0); gpio_set_level(PIN_WIFI_LED, 0);

    gpio_config_t in = {
        .pin_bit_mask = (1ULL << PIN_BUTTON),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    gpio_config(&in);
    gpio_install_isr_service(0);
    gpio_isr_handler_add(PIN_BUTTON, button_isr, NULL);
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase(); nvs_flash_init();
    }
    gpio_setup();
    esp_log_level_set("mqtt_client", ESP_LOG_DEBUG);
    esp_log_level_set("esp_mqtt_glue", ESP_LOG_DEBUG);

    s_q_cloud  = xQueueCreate(1, sizeof(sensor_msg_t));
    s_q_notify = xQueueCreate(8, sizeof(sensor_msg_t));
    s_q_ctrl   = xQueueCreate(8, sizeof(ctrl_msg_t));
    s_q_btn    = xQueueCreate(8, 16);
    s_net_evt  = xEventGroupCreate();

    esp_rmaker_console_init();
    app_network_init();                    /* creates netif + default event loop */
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, net_event_handler, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, net_event_handler, NULL);
    esp_event_handler_register(RMAKER_OTA_EVENT, ESP_EVENT_ANY_ID, ota_event_handler, NULL);
    ESP_ERROR_CHECK(esp_event_handler_register(RMAKER_COMMON_EVENT, RMAKER_MQTT_EVENT_CONNECTED,
                                               mqtt_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(RMAKER_COMMON_EVENT, RMAKER_MQTT_EVENT_DISCONNECTED,
                                               mqtt_event_handler, NULL));

    esp_rmaker_config_t cfg = { .enable_time_sync = true };
    esp_rmaker_node_t *node = esp_rmaker_node_init(&cfg, "Env Monitor", "Environment Monitor");
    if (!node) { ESP_LOGE(TAG, "Node init failed"); vTaskDelete(NULL); return; }

    /* Sensor device (Alexa/Google see it as a temperature sensor) */
    s_sensor_dev = esp_rmaker_device_create("Room Sensor", ESP_RMAKER_DEVICE_TEMP_SENSOR, NULL);
    esp_rmaker_device_add_cb(s_sensor_dev, write_cb, NULL);
    esp_rmaker_device_add_param(s_sensor_dev, esp_rmaker_name_param_create(ESP_RMAKER_DEF_NAME_PARAM, "Room Sensor"));
    s_temp_param = esp_rmaker_param_create("Temperature", ESP_RMAKER_PARAM_TEMPERATURE,
                                           esp_rmaker_float(25.0),
                                           PROP_FLAG_READ | PROP_FLAG_SIMPLE_TIME_SERIES);
    esp_rmaker_param_add_ui_type(s_temp_param, ESP_RMAKER_UI_TEXT);
    esp_rmaker_device_add_param(s_sensor_dev, s_temp_param);
    esp_rmaker_device_assign_primary_param(s_sensor_dev, s_temp_param);
    s_hum_param = esp_rmaker_param_create("Humidity", NULL, esp_rmaker_float(50.0),
                                          PROP_FLAG_READ | PROP_FLAG_SIMPLE_TIME_SERIES);
    esp_rmaker_param_add_ui_type(s_hum_param, ESP_RMAKER_UI_TEXT);
    esp_rmaker_device_add_param(s_sensor_dev, s_hum_param);
    s_thr_param = esp_rmaker_param_create("Threshold", NULL, esp_rmaker_int(DEFAULT_THRESHOLD_C),
                                          PROP_FLAG_READ | PROP_FLAG_WRITE | PROP_FLAG_PERSIST);
    esp_rmaker_param_add_ui_type(s_thr_param, ESP_RMAKER_UI_SLIDER);
    esp_rmaker_param_add_bounds(s_thr_param, esp_rmaker_int(20), esp_rmaker_int(60), esp_rmaker_int(1));
    esp_rmaker_device_add_param(s_sensor_dev, s_thr_param);
    esp_rmaker_node_add_device(node, s_sensor_dev);

    /* Fan device ("Alexa, turn on the fan") */
    s_fan_dev = esp_rmaker_device_create("Fan", ESP_RMAKER_DEVICE_FAN, NULL);
    esp_rmaker_device_add_cb(s_fan_dev, write_cb, NULL);
    esp_rmaker_device_add_param(s_fan_dev, esp_rmaker_name_param_create(ESP_RMAKER_DEF_NAME_PARAM, "Fan"));
    s_fan_param = esp_rmaker_param_create(ESP_RMAKER_DEF_POWER_NAME, ESP_RMAKER_PARAM_POWER,
                                          esp_rmaker_bool(false), PROP_FLAG_READ | PROP_FLAG_WRITE);
    esp_rmaker_param_add_ui_type(s_fan_param, ESP_RMAKER_UI_TOGGLE);
    esp_rmaker_device_add_param(s_fan_dev, s_fan_param);
    esp_rmaker_device_assign_primary_param(s_fan_dev, s_fan_param);
    esp_rmaker_node_add_device(node, s_fan_dev);

    esp_rmaker_ota_enable_default();    /* OTA from RainMaker cloud */
    app_insights_enable();              /* Requires RainMaker node initialization. */

    /* Tasks */
    xTaskCreate(sensor_task,  "sensor",  3072, NULL, 5, &s_sensor_task);
    xTaskCreate(cloud_task,   "cloud",   4096, NULL, 4, NULL);
    xTaskCreate(notify_task,  "notify",  4096, NULL, 4, NULL);
    xTaskCreate(control_task, "control", 2048, NULL, 6, NULL);
    xTaskCreate(net_task,     "net",     3072, NULL, 5, NULL);
    xTaskCreate(button_task,  "button",  3072, NULL, 7, NULL);

    TimerHandle_t tmr = xTimerCreate("sample", pdMS_TO_TICKS(SAMPLE_PERIOD_MS), pdTRUE, NULL, sample_timer_cb);
    xTimerStart(tmr, 0);
    xTaskNotifyGive(s_sensor_task);     /* first reading immediately */

    esp_rmaker_start();
    err = app_network_start(POP_TYPE_RANDOM);   /* BLE/SoftAP provisioning via RainMaker app */
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi start failed");
        abort();
    }
}
