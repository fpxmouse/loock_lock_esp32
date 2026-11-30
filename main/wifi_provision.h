#pragma once
#include <stdbool.h>
#include "esp_err.h"

/*
 * SoftAP provisioning fallback.
 *
 * When the device boots with an unconfigured (placeholder) Wi-Fi SSID, it
 * starts an access point named "LockBridge-XXXX" (password 12345678) with a
 * captive portal at http://192.168.4.1/ . The user can configure Wi-Fi
 * (SSID/password) plus the lock MAC and 32-byte LTMK in one shot; settings
 * are persisted to NVS and the device reboots into normal STA mode.
 */

/* Returns true when Wi-Fi is still the compiled placeholder (needs provisioning). */
bool wifi_provision_needed(void);

/* FreeRTOS task wrapper: starts SoftAP + DNS captive portal + config HTTP server. Self-deletes. */
void wifi_provision_task(void *arg);
