#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "lock_config.h"
#include "wifi_provision.h"

static const char *TAG = "WIFI_PROV";

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif

#define PROV_AP_PASS        "12345678"
#define PROV_GATEWAY_IP     0xC0A80401   /* 192.168.4.1 (network order friendly) */
#define PROV_GATEWAY_STR    "192.168.4.1"

static httpd_handle_t s_prov_server = NULL;

bool wifi_provision_needed(void)
{
    /* Placeholder SSID means the device has never been configured. */
    return (strncmp(g_lock_cfg.wifi_ssid, "YOUR_WIFI_SSID", 14) == 0) ||
           (g_lock_cfg.wifi_ssid[0] == '\0');
}

/* ---------------- DNS captive portal (UDP 53) ---------------- */
static void dns_task(void *arg)
{
    (void)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "DNS socket failed");
        vTaskDelete(NULL);
        return;
    }
    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(53);
    serv_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        ESP_LOGE(TAG, "DNS bind failed");
        close(sock);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "DNS captive portal listening on UDP 53 -> %s", PROV_GATEWAY_STR);
    /* Static buffers: keep the large DNS packets off the task stack. */
    static uint8_t s_dns_buf[512];
    static uint8_t s_dns_resp[512];
    uint8_t *buf = s_dns_buf;
    while (1) {
        struct sockaddr_in client;
        socklen_t clen = sizeof(client);
        int n = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&client, &clen);
        if (n < 12) continue;

        /* Only answer A queries; build a minimal A record response. */
        uint8_t *resp = s_dns_resp;
        memcpy(resp, buf, n);
        resp[2] = 0x81; resp[3] = 0x80;          /* QR=1, RD echoed, RA=1 */
        resp[4] = 0x00; resp[5] = 0x01;           /* QDCOUNT = 1 */
        resp[6] = 0x00; resp[7] = 0x00;           /* ANCOUNT set below */
        resp[8] = 0x00; resp[9] = 0x00;           /* NSCOUNT = 0 */
        resp[10] = 0x00; resp[11] = 0x00;         /* ARCOUNT = 0 */

        /* Walk the first question name (labels terminated by 0). */
        int i = 12;
        while (i < n && buf[i] != 0) i += 1 + buf[i];
        i += 1;                                   /* skip terminating zero */
        if (i + 4 > n) continue;                  /* need QTYPE + QCLASS */
        uint16_t qtype = (uint16_t)((buf[i] << 8) | buf[i + 1]);
        int qend = i + 4;                         /* end of first question */

        if (qtype == 1) {                         /* A record requested */
            resp[6] = 0x00; resp[7] = 0x01;       /* ANCOUNT = 1 */
            resp[qend++] = 0xC0; resp[qend++] = 0x0C; /* NAME pointer -> question */
            resp[qend++] = 0x00; resp[qend++] = 0x01; /* TYPE A */
            resp[qend++] = 0x00; resp[qend++] = 0x01; /* CLASS IN */
            resp[qend++] = 0x00; resp[qend++] = 0x00;
            resp[qend++] = 0x00; resp[qend++] = 0x3C; /* TTL 60s */
            resp[qend++] = 0x00; resp[qend++] = 0x04; /* RDLENGTH 4 */
            resp[qend++] = 192; resp[qend++] = 168;
            resp[qend++] = 4;   resp[qend++] = 1;
        }
        sendto(sock, resp, qend, 0, (struct sockaddr *)&client, clen);
    }
}

/* ---------------- Config HTTP server ---------------- */
static const char *PROV_PAGE =
    "<!DOCTYPE html><html lang='zh-CN'><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>LockBridge 配网</title>"
    "<style>"
    "*{box-sizing:border-box}body{margin:0;font-family:-apple-system,Segoe UI,Roboto,Arial,sans-serif;"
    "background:#f2f4f7;color:#1d2129;display:flex;align-items:center;justify-content:center;min-height:100vh;padding:16px}"
    ".card{background:#fff;width:100%;max-width:420px;padding:28px 24px;border-radius:16px;box-shadow:0 8px 30px rgba(0,0,0,.08)}"
    "h1{font-size:20px;margin:0 0 4px}.sub{color:#86909c;font-size:13px;margin-bottom:20px}"
    "label{display:block;font-size:13px;font-weight:600;margin:14px 0 6px}"
    "input{width:100%;padding:11px 12px;border:1px solid #dcdee0;border-radius:8px;font-size:15px;outline:none}"
    "input:focus{border-color:#165dff}.hint{font-size:11px;color:#86909c;margin-top:4px}"
    "button{width:100%;margin-top:22px;padding:13px;border:0;border-radius:8px;background:#165dff;color:#fff;font-size:16px;font-weight:600}"
    "button:disabled{opacity:.6}.msg{margin-top:14px;font-size:13px;text-align:center;min-height:18px}"
    ".ok{color:#00b42a}.err{color:#f53f3f}"
    "</style></head><body><div class='card'>"
    "<h1>LockBridge 配网</h1><div class='sub'>首次使用：连接家里 Wi-Fi 并配置门锁</div>"
    "<form id='f'>"
    "<label>Wi-Fi 名称 (SSID)</label><input id='ssid' autocomplete='off' placeholder='2.4GHz Wi-Fi 名称'>"
    "<label>Wi-Fi 密码</label><input id='pass' type='password' autocomplete='off' placeholder='无密码可留空'>"
    "<div class='hint'>ESP32 仅支持 2.4GHz 网络</div>"
    "<label>门锁 MAC</label><input id='mac' autocomplete='off' placeholder='04:CD:15:AA:BB:CC'>"
    "<label>门锁 LTMK (32字节 / 64位 Hex)</label><input id='ltmk' autocomplete='off' placeholder='64 位十六进制，可稍后在后台填'>"
    "<div class='hint'>密钥仅保存在设备本地 NVS，不会上传</div>"
    "<button id='b' type='submit'>保存并重启</button>"
    "</form><div class='msg' id='m'></div></div>"
    "<script>"
    "document.getElementById('f').onsubmit=async function(e){e.preventDefault();"
    "var m=document.getElementById('m'),b=document.getElementById('b');"
    "var ssid=document.getElementById('ssid').value.trim();"
    "if(!ssid){m.className='msg err';m.textContent='请填写 Wi-Fi 名称';return;}"
    "b.disabled=true;m.className='msg';m.textContent='正在保存...';"
    "var body={ssid:ssid,pass:document.getElementById('pass').value,"
    "mac:document.getElementById('mac').value.trim(),"
    "ltmk:document.getElementById('ltmk').value.trim()};"
    "try{var r=await fetch('/provision',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});"
    "var j=await r.json();m.className='msg '+(j.status==='ok'?'ok':'err');m.textContent=j.message;"
    "if(j.status==='ok'){m.textContent='配置成功！设备重启后连接新网络，请稍后重新访问。';}}"
    "catch(err){m.className='msg err';m.textContent='请求失败：'+err;}"
    "b.disabled=false;};"
    "</script></body></html>";

/* Very small JSON string extractor: finds "key" : "value" */
static bool json_get_str(const char *json, const char *key, char *out, size_t out_len)
{
    char needle[32];
    snprintf(needle, sizeof(needle), "\"%s\"", key);
    const char *p = strstr(json, needle);
    if (!p) return false;
    p = strchr(p, ':');
    if (!p) return false;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '"') return false;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < out_len) {
        /* handle simple escape sequences */
        if (*p == '\\' && *(p + 1)) {
            p++;
            if (*p == 'n') out[i++] = '\n';
            else if (*p == 't') out[i++] = '\t';
            else out[i++] = *p;
            p++;
        } else {
            out[i++] = *p++;
        }
    }
    out[i] = '\0';
    return true;
}

static esp_err_t prov_root_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, PROV_PAGE, HTTPD_RESP_USE_STRLEN);
}

/* Captive-portal probes: redirect everything else to the config page. */
static esp_err_t prov_any_handler(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    return httpd_resp_send(req, NULL, 0);
}

static void do_restart(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
}

static esp_err_t prov_submit_handler(httpd_req_t *req)
{
    char buf[1024] = {0};
    int ret = httpd_req_recv(req, buf, MIN(req->content_len, sizeof(buf) - 1));
    if (ret <= 0) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"status\":\"error\",\"message\":\"请求为空\"}");
    }
    buf[ret] = '\0';

    char ssid[64] = {0}, pass[64] = {0}, mac[24] = {0}, ltmk[80] = {0};
    json_get_str(buf, "ssid", ssid, sizeof(ssid));
    json_get_str(buf, "pass", pass, sizeof(pass));
    json_get_str(buf, "mac", mac, sizeof(mac));
    json_get_str(buf, "ltmk", ltmk, sizeof(ltmk));
    memset(buf, 0, sizeof(buf));

    httpd_resp_set_type(req, "application/json");
    if (ssid[0] == '\0') {
        return httpd_resp_sendstr(req, "{\"status\":\"error\",\"message\":\"Wi-Fi 名称不能为空\"}");
    }

    /* Save Wi-Fi first. */
    esp_err_t err = lock_config_save_wifi(ssid, pass[0] ? pass : NULL);
    memset(pass, 0, sizeof(pass));
    if (err != ESP_OK) {
        return httpd_resp_sendstr(req, "{\"status\":\"error\",\"message\":\"Wi-Fi 保存失败\"}");
    }

    /* Optionally save lock MAC + plaintext LTMK (encrypt_type 0). */
    if (mac[0] && ltmk[0]) {
        esp_err_t e2 = lock_config_derive_and_save(mac, ltmk, 0, NULL, NULL);
        if (e2 != ESP_OK) {
            return httpd_resp_sendstr(req, "{\"status\":\"error\",\"message\":\"Wi-Fi 已保存，但门锁密钥格式无效\\n请检查 MAC(17字符) 与 LTMK(64位Hex)\"}");
        }
    }
    memset(ltmk, 0, sizeof(ltmk));

    ESP_LOGI(TAG, "Provisioning saved. Rebooting into STA mode...");
    httpd_resp_sendstr(req, "{\"status\":\"ok\",\"message\":\"配置已保存，设备即将重启\"}");
    xTaskCreate(do_restart, "prov_restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

void wifi_provision_task(void *arg)
{
    (void)arg;
    /* Start HTTP server. */
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 80;
    config.max_uri_handlers = 8;
    config.stack_size = 8192;

    esp_err_t ret = httpd_start(&s_prov_server, &config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start provisioning HTTP server: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    httpd_uri_t root_uri = { .uri = "/", .method = HTTP_GET, .handler = prov_root_handler };
    httpd_register_uri_handler(s_prov_server, &root_uri);

    httpd_uri_t submit_uri = { .uri = "/provision", .method = HTTP_POST, .handler = prov_submit_handler };
    httpd_register_uri_handler(s_prov_server, &submit_uri);

    /* Wildcard GET handler for captive portal detection (Android/Apple/Windows probes). */
    httpd_uri_t any_uri = { .uri = "/*", .method = HTTP_GET, .handler = prov_any_handler };
    httpd_register_uri_handler(s_prov_server, &any_uri);

    ESP_LOGI(TAG, "=== Provisioning portal active at http://%s/ ===", PROV_GATEWAY_STR);
    ESP_LOGI(TAG, "=== AP SSID: LockBridge-XXXX / Pass: %s ===", PROV_AP_PASS);

    /* DNS task redirects all lookups to our gateway so phones pop the portal. */
    xTaskCreate(dns_task, "prov_dns", 6144, NULL, 5, NULL);

    vTaskDelete(NULL); /* this function is called from a dedicated task */
}
