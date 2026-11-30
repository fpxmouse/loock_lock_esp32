#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

typedef struct {
    char mac[18];             /* e.g. "04:CD:15:AA:BB:CC" */
    uint8_t ltmk[32];         /* 32-byte derived LTMK binary */
    char ltmk_hex[65];        /* 64-hex string of derived LTMK */
    char wifi_ssid[33];       /* Wi-Fi SSID */
    char wifi_pass[65];       /* Wi-Fi Password */
    char web_pass[33];        /* Web UI login password (default "admin") */
    char unlock_pin[9];       /* 6-digit unlock PIN, second factor for ALL unlock paths */
    bool pin_custom;          /* true only after user replaces the default PIN */

    /* Configurable PIN brute-force policy (persisted in NVS) */
    uint8_t  pin_lock_fail_n;  /* N consecutive wrong tries -> short lockout (default 5) */
    uint32_t pin_lock_sec;     /* short lockout duration in seconds (default 60) */
    uint8_t  pin_ban_fail_n;   /* N consecutive wrong tries -> long ban, 0 = disabled (default 10) */
    uint32_t pin_ban_days;     /* long ban duration in days (default 3) */
    bool     pin_ban_allow_ota; /* during long ban: allow Web OTA / firmware replacement (default true) */

    /* Persistent failure state (NVS, survives power loss) */
    uint32_t pin_fail_count;   /* consecutive wrong PIN count, cleared ONLY by correct PIN */
    int64_t  pin_lock_until;   /* epoch seconds of short-lock expiry; 0 = none, 1 = pending (no clock) */
    int64_t  pin_ban_until;    /* epoch seconds of long-ban expiry; 0 = none, 1 = pending (no clock) */

    char mqtt_broker[64];     /* e.g. "192.168.1.100" */
    uint16_t mqtt_port;       /* e.g. 1883 */
    char mqtt_user[32];       /* e.g. "mqtt_user" */
    char mqtt_pass[32];       /* e.g. "mqtt_password" */
    char mqtt_topic[48];      /* e.g. "lockbridge/loock" */
    char lock_name[32];       /* e.g. "鹿客门锁" */
    uint16_t auto_lock_sec;   /* e.g. 4 seconds */
    bool is_configured;
} lock_config_t;

typedef struct {
    uint8_t battery;            /* 0..100, 255 = unknown */
    int     child_lock;         /* 1 = ON, 0 = OFF, -1 = unknown */
    int     anti_lock;          /* 1 = ON, 0 = OFF, -1 = unknown */
    int     door_state;         /* 1 = CLOSED, 0 = OPEN, 0xF3 = AJAR, 0xF4 = UNLOCKED_CLOSED, -1 = unknown */
    char    door_state_str[24]; /* "CLOSED", "OPEN", "AJAR", "UNLOCKED_CLOSED", "UNKNOWN" */
    char    lock_state_str[16]; /* "LOCKED", "UNLOCKED", "UNLOCKING" */
    uint32_t last_update;       /* system tick */
} lock_live_state_t;

extern lock_config_t g_lock_cfg;
extern lock_live_state_t g_lock_state;

/* Load configuration from NVS (or fallback to compiled defaults) */
esp_err_t lock_config_init(void);

/*
 * Derives the real LTMK from (raw_ltmk_hex, encrypt_type, pin, optional iv_hex),
 * securely wipes the PIN from memory, and saves ONLY (mac, derived_ltmk) to NVS.
 * PIN is NEVER persisted to flash!
 */
esp_err_t lock_config_derive_and_save(const char *mac,
                                     const char *raw_ltmk_hex,
                                     int encrypt_type,
                                     const char *pin,
                                     const char *iv_hex);

/* Save updated MQTT settings to NVS */
esp_err_t lock_config_save_mqtt(const char *broker, uint16_t port,
                               const char *user, const char *pass,
                               const char *topic, const char *name,
                               uint16_t auto_lock_sec);

/* Save updated Wi-Fi settings to NVS */
esp_err_t lock_config_save_wifi(const char *ssid, const char *pass);

/* Save updated Web UI login password to NVS */
esp_err_t lock_config_save_web_pass(const char *new_pass);

/* Save the 6-digit unlock PIN (second factor). Rejects default "123456". */
esp_err_t lock_config_save_unlock_pin(const char *new_pin);

/* PIN verification result codes */
typedef enum {
    PIN_CHECK_OK = 0,
    PIN_CHECK_NOT_CONFIGURED,  /* still default PIN, must be changed first */
    PIN_CHECK_WRONG,
    PIN_CHECK_LOCKED,          /* short lockout active (N wrong tries) */
    PIN_CHECK_BANNED,          /* long ban active (N wrong tries, several days) */
    PIN_CHECK_MISSING,         /* no PIN supplied in command */
    PIN_CHECK_NO_CLOCK,        /* restriction active but gateway clock not synced yet */
} pin_check_result_t;

/* Verify a PIN for unlock.
 *
 * Policy and failure state are stored in NVS, so lockouts survive reboot/power
 * loss. Only a correct PIN clears the failure counter and any active restriction.
 * A wrong PIN submitted while a restriction is active is rejected without
 * incrementing the counter or extending the restriction.
 */
pin_check_result_t lock_config_check_pin(const char *pin);

/* Human-readable message for a PIN result code (static, no remaining time) */
const char *lock_config_pin_message(pin_check_result_t result);

/* Human-readable message including remaining time for LOCKED/BANNED states.
 * Caller supplies the buffer (at least 160 bytes recommended). */
void lock_config_pin_message_ex(pin_check_result_t result, char *buf, size_t buflen);

/* Remaining restriction seconds (max of short lock and long ban, 0 if none).
 * Returns 0 when clock is not synced; use PIN_CHECK_NO_CLOCK messaging then. */
uint32_t lock_config_pin_lock_remaining(void);

/* Save configurable brute-force policy. Values are range-clamped. */
esp_err_t lock_config_save_pin_policy(uint8_t lock_fail_n, uint32_t lock_sec,
                                      uint8_t ban_fail_n, uint32_t ban_days,
                                      bool ban_allow_ota);

/* True while a long ban is active (including pending-clock sentinel).
 * Used to gate OTA / firmware replacement according to user policy. */
bool lock_config_pin_is_banned(void);

/* Human-readable one-line state for the Web UI, e.g. "错误 3 次 · 正常" or
 * "禁用中，剩余 2 天 3 小时"。Caller supplies the buffer. */
void lock_config_pin_state_summary(char *buf, size_t buflen);
