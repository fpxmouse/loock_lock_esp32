#include "lock_config.h"
#include <string.h>
#include <stdio.h>
#include <time.h>
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_rom_md5.h"
#include "psa/crypto.h"
#include "security_chip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "LOCK_CFG";
static const char *NVS_NS = "lock_cfg";
static const char *DEFAULT_IV_HEX = "7aa4c68c590d4031b980d98b41023800";
static const char *DEFAULT_UNLOCK_PIN = "123456";

/* PIN brute-force policy defaults. All values are user-configurable via Web UI
 * and persisted in NVS together with the failure state. */
#define PIN_DEFAULT_LOCK_FAIL_N   5
#define PIN_DEFAULT_LOCK_SEC      60
#define PIN_DEFAULT_BAN_FAIL_N    10
#define PIN_DEFAULT_BAN_DAYS      3
#define PIN_DEFAULT_BAN_ALLOW_OTA 1  /* firmware upgrade allowed during long ban by default */
#define PIN_MIN_VALID_EPOCH       1600000000LL  /* 2020-09-13, clock sanity check */
#define PIN_PENDING_CLOCK         1             /* sentinel: lock set while clock unsynced */

lock_config_t g_lock_cfg = {0};
lock_live_state_t g_lock_state = {
    .battery = 255,
    .child_lock = -1,
    .anti_lock = -1,
    .door_state = -1,
    .door_state_str = "未知",
    .lock_state_str = "LOCKED",
    .last_update = 0,
};

static void bytes_to_hex(const uint8_t *in, size_t len, char *out)
{
    for (size_t i = 0; i < len; i++) {
        sprintf(out + i * 2, "%02x", in[i]);
    }
    out[len * 2] = '\0';
}

esp_err_t lock_config_init(void)
{
    memset(&g_lock_cfg, 0, sizeof(g_lock_cfg));

    /* Set default Wi-Fi parameters (Configure via Web UI) */
    snprintf(g_lock_cfg.wifi_ssid, sizeof(g_lock_cfg.wifi_ssid), "%s", "YOUR_WIFI_SSID");
    snprintf(g_lock_cfg.wifi_pass, sizeof(g_lock_cfg.wifi_pass), "%s", "YOUR_WIFI_PASSWORD");

    /* Set default MQTT broker parameters (Configure via Web UI) */
    snprintf(g_lock_cfg.mqtt_broker, sizeof(g_lock_cfg.mqtt_broker), "%s", "192.168.1.100");
    g_lock_cfg.mqtt_port = 1883;
    snprintf(g_lock_cfg.mqtt_user, sizeof(g_lock_cfg.mqtt_user), "%s", "mqtt_user");
    snprintf(g_lock_cfg.mqtt_pass, sizeof(g_lock_cfg.mqtt_pass), "%s", "mqtt_password");
    snprintf(g_lock_cfg.mqtt_topic, sizeof(g_lock_cfg.mqtt_topic), "%s", "lockbridge/loock");
    snprintf(g_lock_cfg.lock_name, sizeof(g_lock_cfg.lock_name), "%s", "鹿客门锁");
    g_lock_cfg.auto_lock_sec = 4;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        size_t len = sizeof(g_lock_cfg.mac);
        if (nvs_get_str(handle, "mac", g_lock_cfg.mac, &len) != ESP_OK) {
            snprintf(g_lock_cfg.mac, sizeof(g_lock_cfg.mac), "%s", LOCK_MAC_STR);
        }

        len = sizeof(g_lock_cfg.ltmk_hex);
        if (nvs_get_str(handle, "ltmk", g_lock_cfg.ltmk_hex, &len) == ESP_OK && strlen(g_lock_cfg.ltmk_hex) == 64) {
            sc_hex_to_bytes(g_lock_cfg.ltmk_hex, g_lock_cfg.ltmk, 32);
            g_lock_cfg.is_configured = true;
        } else {
            /* Fallback to compiled default if valid and not dummy placeholder */
            snprintf(g_lock_cfg.ltmk_hex, sizeof(g_lock_cfg.ltmk_hex), "%s", LOCK_LTMK_HEX);
            if (sc_hex_to_bytes(g_lock_cfg.ltmk_hex, g_lock_cfg.ltmk, 32) == 0 &&
                strcmp(LOCK_LTMK_HEX, "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff") != 0) {
                g_lock_cfg.is_configured = true;
            } else {
                g_lock_cfg.is_configured = false;
            }
        }

        len = sizeof(g_lock_cfg.wifi_ssid);
        nvs_get_str(handle, "wifi_ssid", g_lock_cfg.wifi_ssid, &len);
        len = sizeof(g_lock_cfg.wifi_pass);
        nvs_get_str(handle, "wifi_pass", g_lock_cfg.wifi_pass, &len);

        len = sizeof(g_lock_cfg.mqtt_broker);
        nvs_get_str(handle, "mqtt_broker", g_lock_cfg.mqtt_broker, &len);
        nvs_get_u16(handle, "mqtt_port", &g_lock_cfg.mqtt_port);
        len = sizeof(g_lock_cfg.mqtt_user);
        nvs_get_str(handle, "mqtt_user", g_lock_cfg.mqtt_user, &len);
        len = sizeof(g_lock_cfg.mqtt_pass);
        nvs_get_str(handle, "mqtt_pass", g_lock_cfg.mqtt_pass, &len);
        len = sizeof(g_lock_cfg.mqtt_topic);
        nvs_get_str(handle, "mqtt_topic", g_lock_cfg.mqtt_topic, &len);
        len = sizeof(g_lock_cfg.lock_name);
        nvs_get_str(handle, "lock_name", g_lock_cfg.lock_name, &len);
        nvs_get_u16(handle, "auto_lock_sec", &g_lock_cfg.auto_lock_sec);
        if (g_lock_cfg.auto_lock_sec == 0) g_lock_cfg.auto_lock_sec = 4;

        len = sizeof(g_lock_cfg.web_pass);
        if (nvs_get_str(handle, "web_pass", g_lock_cfg.web_pass, &len) != ESP_OK || g_lock_cfg.web_pass[0] == '\0') {
            snprintf(g_lock_cfg.web_pass, sizeof(g_lock_cfg.web_pass), "%s", "admin");
        }

        len = sizeof(g_lock_cfg.unlock_pin);
        if (nvs_get_str(handle, "unlock_pin", g_lock_cfg.unlock_pin, &len) != ESP_OK ||
            g_lock_cfg.unlock_pin[0] == '\0') {
            snprintf(g_lock_cfg.unlock_pin, sizeof(g_lock_cfg.unlock_pin), "%s", DEFAULT_UNLOCK_PIN);
        }
        uint8_t pin_custom = 0;
        nvs_get_u8(handle, "pin_custom", &pin_custom);
        g_lock_cfg.pin_custom = (pin_custom == 1 && strlen(g_lock_cfg.unlock_pin) == 6);

        /* Brute-force policy (persisted; defaults applied when absent) */
        uint8_t u8v = 0;
        uint32_t u32v = 0;
        if (nvs_get_u8(handle, "pin_lock_fail_n", &u8v) != ESP_OK || u8v == 0) u8v = PIN_DEFAULT_LOCK_FAIL_N;
        g_lock_cfg.pin_lock_fail_n = u8v;
        if (nvs_get_u32(handle, "pin_lock_sec", &u32v) != ESP_OK || u32v == 0) u32v = PIN_DEFAULT_LOCK_SEC;
        g_lock_cfg.pin_lock_sec = u32v;
        if (nvs_get_u8(handle, "pin_ban_fail_n", &u8v) != ESP_OK) u8v = PIN_DEFAULT_BAN_FAIL_N;
        g_lock_cfg.pin_ban_fail_n = u8v;
        if (nvs_get_u32(handle, "pin_ban_days", &u32v) != ESP_OK || u32v == 0) u32v = PIN_DEFAULT_BAN_DAYS;
        g_lock_cfg.pin_ban_days = u32v;
        uint8_t allow_ota = PIN_DEFAULT_BAN_ALLOW_OTA;
        nvs_get_u8(handle, "ban_allow_ota", &allow_ota);  /* absent on older firmware -> default allow */
        g_lock_cfg.pin_ban_allow_ota = (allow_ota != 0);

        /* Persistent failure state — survives reboot and power loss */
        uint32_t fail_cnt = 0;
        nvs_get_u32(handle, "pin_fail_cnt", &fail_cnt);
        g_lock_cfg.pin_fail_count = fail_cnt;
        int64_t until = 0;
        if (nvs_get_i64(handle, "pin_lock_until", &until) != ESP_OK) until = 0;
        g_lock_cfg.pin_lock_until = until;
        until = 0;
        if (nvs_get_i64(handle, "pin_ban_until", &until) != ESP_OK) until = 0;
        g_lock_cfg.pin_ban_until = until;

        nvs_close(handle);
    } else {
        /* Fallback if NVS read failed */
        snprintf(g_lock_cfg.mac, sizeof(g_lock_cfg.mac), "%s", LOCK_MAC_STR);
        snprintf(g_lock_cfg.ltmk_hex, sizeof(g_lock_cfg.ltmk_hex), "%s", LOCK_LTMK_HEX);
        snprintf(g_lock_cfg.unlock_pin, sizeof(g_lock_cfg.unlock_pin), "%s", DEFAULT_UNLOCK_PIN);
        g_lock_cfg.pin_custom = false;
        g_lock_cfg.is_configured = false;
        g_lock_cfg.pin_lock_fail_n = PIN_DEFAULT_LOCK_FAIL_N;
        g_lock_cfg.pin_lock_sec = PIN_DEFAULT_LOCK_SEC;
        g_lock_cfg.pin_ban_fail_n = PIN_DEFAULT_BAN_FAIL_N;
        g_lock_cfg.pin_ban_days = PIN_DEFAULT_BAN_DAYS;
        g_lock_cfg.pin_ban_allow_ota = (PIN_DEFAULT_BAN_ALLOW_OTA != 0);
        g_lock_cfg.pin_fail_count = 0;
        g_lock_cfg.pin_lock_until = 0;
        g_lock_cfg.pin_ban_until = 0;
    }
    if (g_lock_cfg.unlock_pin[0] == '\0') {
        snprintf(g_lock_cfg.unlock_pin, sizeof(g_lock_cfg.unlock_pin), "%s", DEFAULT_UNLOCK_PIN);
    }

    ESP_LOGI(TAG, "Config initialized: MAC=%s, KeyStatus=%s, Wi-Fi=%s, MQTT=%s:%d, Topic=%s, LockName=%s, AutoLock=%ds, UnlockPIN=%s",
             g_lock_cfg.mac, g_lock_cfg.is_configured ? "Ready" : "Not Configured", g_lock_cfg.wifi_ssid,
             g_lock_cfg.mqtt_broker, g_lock_cfg.mqtt_port,
             g_lock_cfg.mqtt_topic, g_lock_cfg.lock_name, g_lock_cfg.auto_lock_sec,
             g_lock_cfg.pin_custom ? "custom" : "DEFAULT (must change)");
    return ESP_OK;
}

esp_err_t lock_config_derive_and_save(const char *mac,
                                     const char *raw_ltmk_hex,
                                     int encrypt_type,
                                     const char *pin,
                                     const char *iv_hex)
{
    if (!mac || strlen(mac) != 17 || !raw_ltmk_hex || strlen(raw_ltmk_hex) != 64) {
        ESP_LOGE(TAG, "Invalid MAC or Raw LTMK length");
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t raw_ltmk[32];
    if (sc_hex_to_bytes(raw_ltmk_hex, raw_ltmk, 32) != 0) {
        ESP_LOGE(TAG, "Bad Raw LTMK hex format");
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t derived[32];
    if (encrypt_type == 0) {
        /* Plaintext LTMK: direct copy */
        memcpy(derived, raw_ltmk, 32);
        ESP_LOGI(TAG, "Encrypt type 0: using raw LTMK directly");
    } else if (encrypt_type == 1) {
        /* Encrypted with MD5(PIN): AES-128-CBC decrypt */
        if (!pin || strlen(pin) == 0) {
            ESP_LOGE(TAG, "PIN code required for encrypt_type=1");
            return ESP_ERR_INVALID_ARG;
        }

        uint8_t md5_key[16];
        md5_context_t md5_ctx;
        esp_rom_md5_init(&md5_ctx);
        esp_rom_md5_update(&md5_ctx, (const uint8_t *)pin, strlen(pin));
        esp_rom_md5_final(md5_key, &md5_ctx);

        const char *use_iv = (iv_hex && strlen(iv_hex) == 32) ? iv_hex : DEFAULT_IV_HEX;
        uint8_t iv[16];
        sc_hex_to_bytes(use_iv, iv, 16);

        psa_crypto_init();

        psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_DECRYPT);
        psa_set_key_algorithm(&attr, PSA_ALG_CBC_NO_PADDING);
        psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
        psa_set_key_bits(&attr, 128);

        psa_key_id_t key_id = 0;
        psa_status_t status = psa_import_key(&attr, md5_key, 16, &key_id);
        memset(md5_key, 0, sizeof(md5_key));

        if (status != PSA_SUCCESS) {
            ESP_LOGE(TAG, "psa_import_key failed: %d", (int)status);
            return ESP_FAIL;
        }

        psa_cipher_operation_t op = PSA_CIPHER_OPERATION_INIT;
        status = psa_cipher_decrypt_setup(&op, key_id, PSA_ALG_CBC_NO_PADDING);
        if (status == PSA_SUCCESS) {
            status = psa_cipher_set_iv(&op, iv, 16);
        }
        size_t out_len = 0;
        if (status == PSA_SUCCESS) {
            status = psa_cipher_update(&op, raw_ltmk, 32, derived, 32, &out_len);
        }
        size_t finish_len = 0;
        if (status == PSA_SUCCESS) {
            status = psa_cipher_finish(&op, derived + out_len, 32 - out_len, &finish_len);
        }

        psa_cipher_abort(&op);
        psa_destroy_key(key_id);
        memset(iv, 0, sizeof(iv));

        if (status != PSA_SUCCESS) {
            ESP_LOGE(TAG, "PSA AES-CBC decryption failed: %d", (int)status);
            return ESP_FAIL;
        }
        ESP_LOGI(TAG, "Derived plaintext LTMK using PIN successfully (PIN NOT saved to flash)");
    } else {
        ESP_LOGE(TAG, "Unsupported encrypt_type: %d", encrypt_type);
        return ESP_ERR_NOT_SUPPORTED;
    }

    char derived_hex[65];
    bytes_to_hex(derived, 32, derived_hex);

    /* Persist ONLY mac and derived ltmk to NVS (PIN is NEVER saved) */
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open NVS for writing: %s", esp_err_to_name(err));
        return err;
    }

    nvs_set_str(handle, "mac", mac);
    nvs_set_str(handle, "ltmk", derived_hex);
    nvs_commit(handle);
    nvs_close(handle);

    /* Update runtime active configuration */
    snprintf(g_lock_cfg.mac, sizeof(g_lock_cfg.mac), "%s", mac);
    snprintf(g_lock_cfg.ltmk_hex, sizeof(g_lock_cfg.ltmk_hex), "%s", derived_hex);
    memcpy(g_lock_cfg.ltmk, derived, 32);
    g_lock_cfg.is_configured = true;

    ESP_LOGI(TAG, "Configuration updated and saved to NVS! New MAC=%s, LTMK=%s",
             g_lock_cfg.mac, g_lock_cfg.ltmk_hex);
    return ESP_OK;
}

esp_err_t lock_config_save_wifi(const char *ssid, const char *pass)
{
    if (!ssid || strlen(ssid) == 0) return ESP_ERR_INVALID_ARG;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;

    nvs_set_str(handle, "wifi_ssid", ssid);
    if (pass) nvs_set_str(handle, "wifi_pass", pass);

    nvs_commit(handle);
    nvs_close(handle);

    snprintf(g_lock_cfg.wifi_ssid, sizeof(g_lock_cfg.wifi_ssid), "%s", ssid);
    if (pass) snprintf(g_lock_cfg.wifi_pass, sizeof(g_lock_cfg.wifi_pass), "%s", pass);

    ESP_LOGI(TAG, "Wi-Fi settings saved to NVS: SSID=%s", g_lock_cfg.wifi_ssid);
    return ESP_OK;
}

esp_err_t lock_config_save_mqtt(const char *broker, uint16_t port,
                               const char *user, const char *pass,
                               const char *topic, const char *name,
                               uint16_t auto_lock_sec)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;

    if (broker) nvs_set_str(handle, "mqtt_broker", broker);
    if (port > 0) nvs_set_u16(handle, "mqtt_port", port);
    if (user) nvs_set_str(handle, "mqtt_user", user);
    if (pass) nvs_set_str(handle, "mqtt_pass", pass);
    if (topic && strlen(topic) > 0) nvs_set_str(handle, "mqtt_topic", topic);
    if (name && strlen(name) > 0) nvs_set_str(handle, "lock_name", name);
    if (auto_lock_sec > 0) nvs_set_u16(handle, "auto_lock_sec", auto_lock_sec);

    nvs_commit(handle);
    nvs_close(handle);

    if (broker) snprintf(g_lock_cfg.mqtt_broker, sizeof(g_lock_cfg.mqtt_broker), "%s", broker);
    if (port > 0) g_lock_cfg.mqtt_port = port;
    if (user) snprintf(g_lock_cfg.mqtt_user, sizeof(g_lock_cfg.mqtt_user), "%s", user);
    if (pass) snprintf(g_lock_cfg.mqtt_pass, sizeof(g_lock_cfg.mqtt_pass), "%s", pass);
    if (topic && strlen(topic) > 0) snprintf(g_lock_cfg.mqtt_topic, sizeof(g_lock_cfg.mqtt_topic), "%s", topic);
    if (name && strlen(name) > 0) snprintf(g_lock_cfg.lock_name, sizeof(g_lock_cfg.lock_name), "%s", name);
    if (auto_lock_sec > 0) g_lock_cfg.auto_lock_sec = auto_lock_sec;

    ESP_LOGI(TAG, "MQTT settings saved to NVS: broker=%s:%d, user=%s, topic=%s, name=%s, autolock=%ds",
             g_lock_cfg.mqtt_broker, g_lock_cfg.mqtt_port, g_lock_cfg.mqtt_user,
             g_lock_cfg.mqtt_topic, g_lock_cfg.lock_name, g_lock_cfg.auto_lock_sec);
    return ESP_OK;
}

esp_err_t lock_config_save_web_pass(const char *new_pass)
{
    if (!new_pass || strlen(new_pass) == 0) return ESP_ERR_INVALID_ARG;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;

    nvs_set_str(handle, "web_pass", new_pass);
    nvs_commit(handle);
    nvs_close(handle);

    snprintf(g_lock_cfg.web_pass, sizeof(g_lock_cfg.web_pass), "%s", new_pass);
    ESP_LOGI(TAG, "Web UI password updated in NVS: %s", g_lock_cfg.web_pass);
    return ESP_OK;
}

/* ---------- Unlock PIN (second factor) ---------- */

static bool pin_is_six_digits(const char *pin)
{
    if (!pin || strlen(pin) != 6) return false;
    for (size_t i = 0; i < 6; i++) {
        if (pin[i] < '0' || pin[i] > '9') return false;
    }
    return true;
}

esp_err_t lock_config_save_unlock_pin(const char *new_pin)
{
    if (!pin_is_six_digits(new_pin)) {
        ESP_LOGE(TAG, "Unlock PIN must be exactly 6 digits");
        return ESP_ERR_INVALID_ARG;
    }
    if (strcmp(new_pin, DEFAULT_UNLOCK_PIN) == 0) {
        ESP_LOGE(TAG, "Refusing to keep the default unlock PIN");
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;

    bool ban_active = (g_lock_cfg.pin_ban_until != 0);

    err = nvs_set_str(handle, "unlock_pin", new_pin);
    if (err == ESP_OK) err = nvs_set_u8(handle, "pin_custom", 1);
    /* A long ban is strict: changing the PIN must NOT bypass it. Only a short
     * lockout and its failure counter are cleared when no ban is active. */
    if (err == ESP_OK && !ban_active) err = nvs_set_u32(handle, "pin_fail_cnt", 0);
    if (err == ESP_OK) err = nvs_set_i64(handle, "pin_lock_until", 0);
    if (err == ESP_OK && !ban_active) err = nvs_set_i64(handle, "pin_ban_until", 0);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    if (err != ESP_OK) return err;

    snprintf(g_lock_cfg.unlock_pin, sizeof(g_lock_cfg.unlock_pin), "%s", new_pin);
    g_lock_cfg.pin_custom = true;
    g_lock_cfg.pin_lock_until = 0;
    if (!ban_active) {
        g_lock_cfg.pin_fail_count = 0;
        g_lock_cfg.pin_ban_until = 0;
    }

    /* Never log the PIN itself */
    ESP_LOGI(TAG, "Unlock PIN saved to NVS (custom=1)%s. PIN value is never logged.",
             ban_active ? ", long ban preserved" : ", failure state cleared");
    return ESP_OK;
}

/* ---------- Persistent lockout / ban state ---------- */

static bool pin_clock_ok(void)
{
    return (int64_t)time(NULL) >= PIN_MIN_VALID_EPOCH;
}

static void pin_persist_state(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, "pin_fail_cnt", g_lock_cfg.pin_fail_count);
    nvs_set_i64(h, "pin_lock_until", g_lock_cfg.pin_lock_until);
    nvs_set_i64(h, "pin_ban_until", g_lock_cfg.pin_ban_until);
    nvs_commit(h);
    nvs_close(h);
}

/* Correct PIN (or PIN replacement) is the ONLY way to clear the failure state. */
static void pin_clear_state(void)
{
    g_lock_cfg.pin_fail_count = 0;
    g_lock_cfg.pin_lock_until = 0;
    g_lock_cfg.pin_ban_until = 0;
    pin_persist_state();
}

/* If a restriction was set while SNTP was not ready, start its full duration
 * from the moment the clock becomes valid. Fails safe (stays locked) instead of
 * silently expiring on reboot. */
static void pin_resolve_pending(void)
{
    if (!pin_clock_ok()) return;
    int64_t now = (int64_t)time(NULL);
    bool changed = false;
    if (g_lock_cfg.pin_lock_until == PIN_PENDING_CLOCK) {
        g_lock_cfg.pin_lock_until = now + (int64_t)g_lock_cfg.pin_lock_sec;
        changed = true;
    }
    if (g_lock_cfg.pin_ban_until == PIN_PENDING_CLOCK) {
        g_lock_cfg.pin_ban_until = now + (int64_t)g_lock_cfg.pin_ban_days * 86400;
        changed = true;
    }
    if (changed) {
        ESP_LOGW(TAG, "Pending PIN restriction resolved using synced clock");
        pin_persist_state();
    }
}

static void pin_expire_elapsed(void)
{
    if (!pin_clock_ok()) return;
    int64_t now = (int64_t)time(NULL);
    bool changed = false;
    if (g_lock_cfg.pin_ban_until > 1 && g_lock_cfg.pin_ban_until <= now) {
        g_lock_cfg.pin_ban_until = 0;
        changed = true;
    }
    if (g_lock_cfg.pin_lock_until > 1 && g_lock_cfg.pin_lock_until <= now) {
        g_lock_cfg.pin_lock_until = 0;
        changed = true;
    }
    if (changed) pin_persist_state();
}

esp_err_t lock_config_save_pin_policy(uint8_t lock_fail_n, uint32_t lock_sec,
                                      uint8_t ban_fail_n, uint32_t ban_days,
                                      bool ban_allow_ota)
{
    if (lock_fail_n == 0) lock_fail_n = PIN_DEFAULT_LOCK_FAIL_N;
    if (lock_fail_n > 50) lock_fail_n = 50;
    if (lock_sec < 10) lock_sec = 10;
    if (lock_sec > 7 * 86400) lock_sec = 7 * 86400;
    if (ban_fail_n != 0) {
        if (ban_fail_n <= lock_fail_n) ban_fail_n = lock_fail_n + 1;
        if (ban_fail_n > 100) ban_fail_n = 100;
    }
    if (ban_days == 0) ban_days = PIN_DEFAULT_BAN_DAYS;
    if (ban_days > 365) ban_days = 365;

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_u8(h, "pin_lock_fail_n", lock_fail_n);
    if (err == ESP_OK) err = nvs_set_u32(h, "pin_lock_sec", lock_sec);
    if (err == ESP_OK) err = nvs_set_u8(h, "pin_ban_fail_n", ban_fail_n);
    if (err == ESP_OK) err = nvs_set_u32(h, "pin_ban_days", ban_days);
    if (err == ESP_OK) err = nvs_set_u8(h, "ban_allow_ota", ban_allow_ota ? 1 : 0);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) return err;

    g_lock_cfg.pin_lock_fail_n = lock_fail_n;
    g_lock_cfg.pin_lock_sec = lock_sec;
    g_lock_cfg.pin_ban_fail_n = ban_fail_n;
    g_lock_cfg.pin_ban_days = ban_days;
    g_lock_cfg.pin_ban_allow_ota = ban_allow_ota;
    ESP_LOGI(TAG, "PIN policy saved: short lock %u tries/%u s, long ban %u tries/%u days, OTA during ban %s",
             (unsigned)lock_fail_n, (unsigned)lock_sec, (unsigned)ban_fail_n, (unsigned)ban_days,
             ban_allow_ota ? "allowed" : "blocked");
    return ESP_OK;
}

bool lock_config_pin_is_banned(void)
{
    pin_resolve_pending();
    pin_expire_elapsed();
    return (g_lock_cfg.pin_ban_until != 0);
}

uint32_t lock_config_pin_lock_remaining(void)
{
    pin_resolve_pending();
    pin_expire_elapsed();
    if (!pin_clock_ok()) return 0;

    int64_t now = (int64_t)time(NULL);
    int64_t latest = 0;
    if (g_lock_cfg.pin_lock_until > latest) latest = g_lock_cfg.pin_lock_until;
    if (g_lock_cfg.pin_ban_until > latest) latest = g_lock_cfg.pin_ban_until;
    if (latest <= now) return 0;
    return (uint32_t)(latest - now);
}

pin_check_result_t lock_config_check_pin(const char *pin)
{
    pin_resolve_pending();
    pin_expire_elapsed();

    /* Restrictions survive reboot. A long ban is strict: every unlock attempt
     * is refused until it expires, even with the correct PIN. A short lockout
     * is a mild throttle: the correct PIN clears it immediately. */
    bool banned = (g_lock_cfg.pin_ban_until != 0);
    bool short_locked = (g_lock_cfg.pin_lock_until != 0);
    if ((banned || short_locked) && !pin_clock_ok()) return PIN_CHECK_NO_CLOCK;
    if (banned) {
        ESP_LOGW(TAG, "Unlock attempt rejected: long ban active (correct PIN also refused)");
        return PIN_CHECK_BANNED;
    }

    if (!g_lock_cfg.pin_custom) return PIN_CHECK_NOT_CONFIGURED;
    if (!pin || pin[0] == '\0') return PIN_CHECK_MISSING;

    /* Constant-time-ish comparison over fixed 6 bytes to avoid trivial timing leak */
    const char *expected = g_lock_cfg.unlock_pin;
    uint8_t diff = 0;
    for (int i = 0; i < 6; i++) {
        diff |= (uint8_t)(expected[i] ^ (pin[i] ? pin[i] : 0));
    }
    if (strlen(pin) != 6) diff |= 1;

    if (diff == 0) {
        pin_clear_state();
        return PIN_CHECK_OK;
    }

    /* Wrong PIN during a short lockout: reject without incrementing or extending */
    if (short_locked) return PIN_CHECK_LOCKED;

    g_lock_cfg.pin_fail_count++;
    bool use_clock = pin_clock_ok();
    int64_t now = (int64_t)time(NULL);
    pin_check_result_t result = PIN_CHECK_WRONG;

    if (g_lock_cfg.pin_ban_fail_n > 0 &&
        g_lock_cfg.pin_fail_count >= g_lock_cfg.pin_ban_fail_n) {
        g_lock_cfg.pin_ban_until = use_clock
            ? now + (int64_t)g_lock_cfg.pin_ban_days * 86400
            : PIN_PENDING_CLOCK;
        result = use_clock ? PIN_CHECK_BANNED : PIN_CHECK_NO_CLOCK;
        ESP_LOGW(TAG, "Too many failed PIN attempts: long ban triggered (%u day(s))",
                 (unsigned)g_lock_cfg.pin_ban_days);
    } else if (g_lock_cfg.pin_fail_count >= g_lock_cfg.pin_lock_fail_n) {
        g_lock_cfg.pin_lock_until = use_clock
            ? now + (int64_t)g_lock_cfg.pin_lock_sec
            : PIN_PENDING_CLOCK;
        result = use_clock ? PIN_CHECK_LOCKED : PIN_CHECK_NO_CLOCK;
        ESP_LOGW(TAG, "Too many failed PIN attempts: short lock triggered (%u s)",
                 (unsigned)g_lock_cfg.pin_lock_sec);
    } else {
        ESP_LOGW(TAG, "Unlock PIN rejected (consecutive failures %u/%u)",
                 (unsigned)g_lock_cfg.pin_fail_count,
                 (unsigned)g_lock_cfg.pin_lock_fail_n);
    }
    pin_persist_state();
    return result;
}

const char *lock_config_pin_message(pin_check_result_t result)
{
    switch (result) {
        case PIN_CHECK_OK:              return "PIN 验证通过";
        case PIN_CHECK_NOT_CONFIGURED:  return "尚未设置开锁 PIN，请先在 Web 后台「网络安全」页设置 6 位数字 PIN（默认 123456 不可用于开锁）";
        case PIN_CHECK_WRONG:           return "开锁 PIN 错误";
        case PIN_CHECK_LOCKED:          return "PIN 连续错误次数过多，已临时锁定";
        case PIN_CHECK_BANNED:          return "PIN 连续错误次数过多，设备已被长期禁用，须等待到期（正确 PIN 也无法解除）";
        case PIN_CHECK_MISSING:         return "缺少开锁 PIN，请在开锁命令中携带 PIN";
        case PIN_CHECK_NO_CLOCK:        return "网关时钟尚未同步，安全锁定状态仍有效，请稍后重试";
        default:                        return "PIN 验证失败";
    }
}

void lock_config_pin_message_ex(pin_check_result_t result, char *buf, size_t buflen)
{
    if (!buf || buflen == 0) return;
    uint32_t rem = lock_config_pin_lock_remaining();

    switch (result) {
        case PIN_CHECK_LOCKED:
            if (rem > 0) {
                snprintf(buf, buflen, "PIN 连续错误 %u 次，已锁定，剩余 %u 分 %u 秒（正确 PIN 可立即解除）",
                         (unsigned)g_lock_cfg.pin_fail_count,
                         (unsigned)(rem / 60), (unsigned)(rem % 60));
                return;
            }
            break;
        case PIN_CHECK_BANNED:
            if (rem > 0) {
                snprintf(buf, buflen, "PIN 连续错误 %u 次，已禁用，剩余 %u 天 %u 小时（正确 PIN 也无法解除，须等到期）",
                         (unsigned)g_lock_cfg.pin_fail_count,
                         (unsigned)(rem / 86400), (unsigned)((rem % 86400) / 3600));
                return;
            }
            break;
        case PIN_CHECK_NO_CLOCK:
            snprintf(buf, buflen, "%s（连续错误 %u 次，重启不会清零）",
                     lock_config_pin_message(result), (unsigned)g_lock_cfg.pin_fail_count);
            return;
        default:
            break;
    }
    snprintf(buf, buflen, "%s", lock_config_pin_message(result));
}

void lock_config_pin_state_summary(char *buf, size_t buflen)
{
    if (!buf || buflen == 0) return;
    uint32_t rem = lock_config_pin_lock_remaining();
    bool restricted = (g_lock_cfg.pin_lock_until != 0 || g_lock_cfg.pin_ban_until != 0);

    if (restricted && !pin_clock_ok()) {
        snprintf(buf, buflen, "锁定中 · 网关时钟未同步，剩余时间暂不可计算（重启不会清除）");
    } else if (g_lock_cfg.pin_ban_until != 0 && rem > 0) {
        snprintf(buf, buflen, "禁用中 · 剩余 %u 天 %u 小时 · 连续错误 %u 次 · 须等到期",
                 (unsigned)(rem / 86400), (unsigned)((rem % 86400) / 3600),
                 (unsigned)g_lock_cfg.pin_fail_count);
    } else if (g_lock_cfg.pin_lock_until != 0 && rem > 0) {
        snprintf(buf, buflen, "锁定中 · 剩余 %u 分 %u 秒 · 连续错误 %u 次",
                 (unsigned)(rem / 60), (unsigned)(rem % 60),
                 (unsigned)g_lock_cfg.pin_fail_count);
    } else if (!g_lock_cfg.pin_custom) {
        snprintf(buf, buflen, "未设置 PIN · 所有开锁入口已禁用");
    } else {
        snprintf(buf, buflen, "正常 · 连续错误 %u 次（仅正确 PIN 清零）",
                 (unsigned)g_lock_cfg.pin_fail_count);
    }
}
