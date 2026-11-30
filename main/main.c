#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lock_config.h"
#include "miot_ble.h"
#include "mqtt_handler.h"
#include "net_log.h"
#include "ota_server.h"
#include "wifi_provision.h"
#include "esp_sntp.h"

static const char *TAG = "APP_MAIN";

/* IP obtained in the small sys_evt task context; defer heavy init to its own task
   so that httpd_start()/mqtt init stack usage cannot overflow sys_evt. */
static char g_got_ip_str[32];

static void network_init_task(void *arg)
{
    net_log_start(g_got_ip_str);

    /* Start HTTP Web UI & OTA Server */
    ota_server_start();

    /* Start Home Assistant MQTT integration */
    mqtt_handler_start();

    /* Start SNTP time sync for OTP generation */
    if (!esp_sntp_enabled()) {
        esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
        esp_sntp_setservername(0, "ntp.aliyun.com");
        esp_sntp_setservername(1, "pool.ntp.org");
        esp_sntp_init();
    }

    ESP_LOGI(TAG, "=======================================================");
    ESP_LOGI(TAG, "=== Network logging active on UDP port %d ===", NET_LOG_PORT);
    ESP_LOGI(TAG, "=== HTTP OTA Web UI active at http://%s/ ===", g_got_ip_str);
    ESP_LOGI(TAG, "=== Home Assistant MQTT connecting to %s:%d ===", g_lock_cfg.mqtt_broker, g_lock_cfg.mqtt_port);
    ESP_LOGI(TAG, "=== System ready. Waiting for explicit unlock command. ===");
    ESP_LOGI(TAG, "=======================================================");
    vTaskDelete(NULL);
}

static void wifi_event_handler(void* arg, esp_event_base_t event_base,
                               int32_t event_id, void* event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "Wi-Fi started, connecting to SSID '%s'...", g_lock_cfg.wifi_ssid);
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *dis = (wifi_event_sta_disconnected_t *)event_data;
        ESP_LOGW(TAG, "Wi-Fi disconnected (reason=%d), reconnecting...", dis->reason);
        mqtt_handler_stop();
        ota_server_stop();
        net_log_stop();
        esp_wifi_connect();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* event = (ip_event_got_ip_t*) event_data;
        esp_ip4addr_ntoa(&event->ip_info.ip, g_got_ip_str, sizeof(g_got_ip_str));
        ESP_LOGI(TAG, "Wi-Fi connected! Got IP: %s", g_got_ip_str);

        /* Run heavy network init in its own task to avoid sys_evt stack overflow. */
        xTaskCreate(network_init_task, "net_init", 8192, NULL, 5, NULL);
    }
}

void app_main(void)
{
    /* 1. NVS Flash init */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_LOGI(TAG, "=== LockBridge ESP32 Starting Up ===");

    /* 2. Load Lock, Wi-Fi & MQTT runtime configuration from NVS */
    lock_config_init();

    /* 3. Initialize BLE stack (enters idle state, does NOT auto-unlock) */
    miot_ble_start();

    /* 4. Network Logging init (hooks vprintf) */
    net_log_init();

    /* 5. TCP/IP and Event Loop init */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    /* 6. Wi-Fi init: SoftAP provisioning if unconfigured, else STA mode */
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,
                                                        ESP_EVENT_ANY_ID,
                                                        &wifi_event_handler,
                                                        NULL,
                                                        &instance_any_id));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT,
                                                        IP_EVENT_STA_GOT_IP,
                                                        &wifi_event_handler,
                                                        NULL,
                                                        &instance_got_ip));

    if (wifi_provision_needed()) {
        /* ---- Unconfigured: open SoftAP captive portal for first-time setup ---- */
        ESP_LOGI(TAG, "Wi-Fi not configured. Starting SoftAP provisioning mode...");
        esp_netif_create_default_wifi_ap();

        wifi_config_t ap_config = {0};
        /* SSID = LockBridge-XXXX (last 4 hex chars of MAC) */
        uint8_t mac[6] = {0};
        esp_wifi_get_mac(WIFI_IF_STA, mac);
        snprintf((char *)ap_config.ap.ssid, sizeof(ap_config.ap.ssid),
                 "LockBridge-%02X%02X", mac[4], mac[5]);
        strlcpy((char *)ap_config.ap.password, "12345678", sizeof(ap_config.ap.password));
        ap_config.ap.ssid_len = strlen((char *)ap_config.ap.ssid);
        ap_config.ap.channel = 1;
        ap_config.ap.authmode = WIFI_AUTH_WPA_WPA2_PSK;
        ap_config.ap.max_connection = 4;
        ap_config.ap.beacon_interval = 100;

        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
        ESP_ERROR_CHECK(esp_wifi_start());

        /* Run the provisioning portal in its own task (it self-deletes). */
        xTaskCreate(wifi_provision_task, "wifi_prov", 8192, NULL, 5, NULL);
        ESP_LOGI(TAG, "Provisioning AP started. Connect and open http://192.168.4.1/");
        return;
    }

    /* ---- Configured: normal STA mode ---- */
    esp_netif_create_default_wifi_sta();

    wifi_config_t wifi_config = {0};
    strlcpy((char *)wifi_config.sta.ssid, g_lock_cfg.wifi_ssid, sizeof(wifi_config.sta.ssid));
    strlcpy((char *)wifi_config.sta.password, g_lock_cfg.wifi_pass, sizeof(wifi_config.sta.password));
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Boot complete. Connecting to Wi-Fi SSID '%s'...", g_lock_cfg.wifi_ssid);
}
