#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "lwip/ip4_addr.h"

#include "device.h"
#include "net.h"
#include "wifi_config.h"

#define LAMP_PIN GPIO_NUM_26

#define WIFI_AP_SSID    "ESP32-DieuKhien"
#define WIFI_AP_PASS    "12345678"

static const char *TAG = "SMART_LAMP";
static httpd_handle_t server = NULL;

/* ===== Cau hinh WiFi luu trong NVS (sua qua trang /config, khong can flash lai) ===== */
#define NVS_WIFI_NS "wifi_cfg"
#define CFG_SSID_MAX  32
#define CFG_PASS_MAX  64

static void wifi_cfg_load(char *ssid, size_t ssz, char *pass, size_t psz, int *chan)
{
    snprintf(ssid, ssz, "%s", WIFI_STA_SSID);
    snprintf(pass, psz, "%s", WIFI_STA_PASS);
    *chan = WIFI_AP_CHANNEL;

    nvs_handle_t h;
    if (nvs_open(NVS_WIFI_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t len;
    if (nvs_get_str(h, "ssid", ssid, &len) == ESP_OK) ssid[CFG_SSID_MAX] = 0;
    len = psz;
    if (nvs_get_str(h, "pass", pass, &len) == ESP_OK) pass[CFG_PASS_MAX] = 0;
    uint8_t c = 0;
    if (nvs_get_u8(h, "chan", &c) == ESP_OK && c >= 1 && c <= 13) *chan = c;
    nvs_close(h);
}

static void wifi_cfg_save(const char *ssid, const char *pass, int chan)
{
    nvs_handle_t h;
    if (nvs_open(NVS_WIFI_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "ssid", ssid);
    nvs_set_str(h, "pass", pass);
    nvs_set_u8(h, "chan", (uint8_t)chan);
    nvs_commit(h);
    nvs_close(h);
}

static int urldecode(char *s)
{
    char *w = s;
    for (char *r = s; *r; r++) {
        if (*r == '%' && r[1] && r[2]) {
            int v;
            sscanf(r + 1, "%2x", &v);
            *w++ = (char)v;
            r += 2;
        } else if (*r == '+') {
            *w++ = ' ';
        } else {
            *w++ = *r;
        }
    }
    *w = 0;
    return (int)(w - s);
}

static void html_escape(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (const char *p = in; *p && o + 6 < cap; p++) {
        const char *e = NULL;
        switch (*p) {
        case '&': e = "&amp;"; break;
        case '<': e = "&lt;"; break;
        case '>': e = "&gt;"; break;
        case '"': e = "&quot;"; break;
        }
        if (e) { size_t l = strlen(e); memcpy(out + o, e, l); o += l; }
        else out[o++] = *p;
    }
    out[o] = 0;
}

/* Goi boi device.c khi trang thai on/off thay doi (ke ca tu TCP). */
void lamp_hw_set(int on)
{
    gpio_set_level(LAMP_PIN, on ? 1 : 0);
    ESP_LOGI(TAG, "Den: %s", on ? "BAT" : "TAT");
}

// Trang thai hien thi cho web: dong bo voi device layer.
static bool lamp_state(void)
{
    return device_is_on() != 0;
}

// Trang web dieu khien
static esp_err_t page_handler(httpd_req_t *req)
{
    char html[1500];

    snprintf(html, sizeof(html),
        "<!DOCTYPE html>"
        "<html lang='vi'>"
        "<head>"
        "<meta charset='UTF-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>Dieu khien den ESP32</title>"
        "<style>"
        "body{font-family:Arial;text-align:center;margin:40px 15px;}"
        "button{padding:15px 30px;margin:10px;font-size:20px;}"
        "</style>"
        "</head>"
        "<body>"
        "<h1>Dieu khien den ESP32</h1>"
        "<h2>Trang thai: %s</h2>"
        "<form action='/set' method='get'>"
        "<button name='cmd' value='1'>BAT DEN</button>"
        "<button name='cmd' value='0'>TAT DEN</button>"
        "</form>"
        "<p><a href='/config'>Cai dat WiFi</a></p>"
        "</body></html>",
        lamp_state() ? "DEN DANG BAT" : "DEN DANG TAT"
    );

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);

    return ESP_OK;
}

// Nhan lenh bat/tat tu trinh duyet
static esp_err_t set_handler(httpd_req_t *req)
{
    char query[64] = {0};
    char cmd[8] = {0};

    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        if (httpd_query_key_value(query, "cmd", cmd, sizeof(cmd)) == ESP_OK) {
            if (strcmp(cmd, "1") == 0) {
                device_set_on(1);
            }
            else if (strcmp(cmd, "0") == 0) {
                device_set_on(0);
            }
        }
    }

    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    httpd_resp_send(req, NULL, 0);

    return ESP_OK;
}

// Trang form cau hinh WiFi
static esp_err_t config_get_handler(httpd_req_t *req)
{
    char ssid[CFG_SSID_MAX + 1], pass[CFG_PASS_MAX + 1];
    int chan;
    wifi_cfg_load(ssid, sizeof(ssid), pass, sizeof(pass), &chan);

    char essid[CFG_SSID_MAX * 6 + 1], epass[CFG_PASS_MAX * 6 + 1];
    html_escape(ssid, essid, sizeof(essid));
    html_escape(pass, epass, sizeof(epass));

    char html[2200];
    snprintf(html, sizeof(html),
        "<!DOCTYPE html><html lang='vi'><head>"
        "<meta charset='UTF-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>Cau hinh WiFi</title>"
        "<style>body{font-family:Arial;max-width:420px;margin:30px auto;padding:0 15px;}"
        "input,button{width:100%%;padding:10px;margin:6px 0;box-sizing:border-box;}"
        "</style></head><body>"
        "<h2>Cau hinh WiFi</h2>"
        "<form action='/config' method='post'>"
        "<label>SSID WiFi nha (de trong = chi AP)</label>"
        "<input name='ssid' value='%s' maxlength='%d'>"
        "<label>Mat khau WiFi</label>"
        "<input name='pass' value='%s' maxlength='%d'>"
        "<label>Kenh AP (1-13, phai trung kenh router)</label>"
        "<input name='chan' value='%d' inputmode='numeric' maxlength='2'>"
        "<button type='submit'>Luu &amp; Khoi dong lai</button>"
        "</form>"
        "<p><a href='/'>Quay lai trang dieu khien</a></p>"
        "</body></html>",
        essid, CFG_SSID_MAX, epass, CFG_PASS_MAX, chan);

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

// Luu cau hinh WiFi tu form (POST /config, body dang urlencoded)
static esp_err_t config_post_handler(httpd_req_t *req)
{
    char body[384] = {0};
    int len = req->content_len;
    if (len <= 0 || len >= (int)sizeof(body)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad request");
        return ESP_OK;
    }
    int r = httpd_req_recv(req, body, len);
    if (r <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_OK;
    }
    body[r] = 0;

    char ssid[CFG_SSID_MAX + 1] = "", pass[CFG_PASS_MAX + 1] = "";
    int chan = WIFI_AP_CHANNEL;

    char *save = NULL;
    for (char *tok = strtok_r(body, "&", &save); tok;
         tok = strtok_r(NULL, "&", &save)) {
        char *eq = strchr(tok, '=');
        if (!eq) continue;
        *eq = 0;
        urldecode(tok);
        urldecode(eq + 1);
        if (strcmp(tok, "ssid") == 0) {
            snprintf(ssid, sizeof(ssid), "%s", eq + 1);
        } else if (strcmp(tok, "pass") == 0) {
            snprintf(pass, sizeof(pass), "%s", eq + 1);
        } else if (strcmp(tok, "chan") == 0) {
            chan = atoi(eq + 1);
        }
    }
    if (chan < 1 || chan > 13) chan = WIFI_AP_CHANNEL;

    wifi_cfg_save(ssid, pass, chan);
    ESP_LOGI(TAG, "WiFi cfg saved: ssid='%s' chan=%d -> reboot", ssid, chan);

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr(req, "<html><body><h3>Da luu. ESP32 khoi dong lai...</h3></body></html>");
    vTaskDelay(pdMS_TO_TICKS(800));
    esp_restart();
    return ESP_OK;
}

// Khoi dong WebServer
static void webserver_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();

    if (httpd_start(&server, &config) == ESP_OK) {

        httpd_uri_t root_uri = {
            .uri = "/",
            .method = HTTP_GET,
            .handler = page_handler,
            .user_ctx = NULL
        };

        httpd_uri_t set_uri = {
            .uri = "/set",
            .method = HTTP_GET,
            .handler = set_handler,
            .user_ctx = NULL
        };

        httpd_uri_t cfg_get_uri = {
            .uri = "/config",
            .method = HTTP_GET,
            .handler = config_get_handler,
            .user_ctx = NULL
        };

        httpd_uri_t cfg_post_uri = {
            .uri = "/config",
            .method = HTTP_POST,
            .handler = config_post_handler,
            .user_ctx = NULL
        };

        httpd_register_uri_handler(server, &root_uri);
        httpd_register_uri_handler(server, &set_uri);
        httpd_register_uri_handler(server, &cfg_get_uri);
        httpd_register_uri_handler(server, &cfg_post_uri);

        ESP_LOGI(TAG, "WebServer da khoi dong");
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base,
                               int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_AP_START) {
        ESP_LOGI(TAG, "AP da phat song");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "STA bat dau ket noi");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        ESP_LOGI(TAG, "STA da ket noi AP");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *d = data;
        ESP_LOGW(TAG, "STA mat ket noi, reason=%d - thu lai sau 3s", d->reason);
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "STA got IP: " IPSTR, IP2STR(&e->ip_info.ip));
    }
}

// Khoi dong WiFi che do APSTA: AP "ESP32-DieuKhien" + STA vao WiFi nha
// (STA can app desktop quet/ket noi qua LAN).
static void wifi_start(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL, NULL));

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    char sta_ssid[CFG_SSID_MAX + 1], sta_pass[CFG_PASS_MAX + 1];
    int ap_chan;
    wifi_cfg_load(sta_ssid, sizeof(sta_ssid), sta_pass, sizeof(sta_pass), &ap_chan);

    wifi_config_t sta_cfg = {0};
    int have_sta = 0;
    if (sta_ssid[0]) {
        size_t sl = strlen(sta_ssid), pl = strlen(sta_pass);
        if (sl >= sizeof sta_cfg.sta.ssid) sl = sizeof sta_cfg.sta.ssid - 1;
        if (pl >= sizeof sta_cfg.sta.password) pl = sizeof sta_cfg.sta.password - 1;
        memcpy(sta_cfg.sta.ssid, sta_ssid, sl);
        memcpy(sta_cfg.sta.password, sta_pass, pl);
        sta_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
        have_sta = 1;
    }

    /* Pha 1: quet WiFi o che do STA de tim kenh cua SSID dich.
     * Can thiet vi APSTA khoa STA theo kenh AP -> dat AP trung kenh router. */
    if (have_sta) {
        static wifi_ap_record_t rec[16];   /* ~3KB -> de static, khong dung stack */
        uint16_t n = 16;

        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
        ESP_ERROR_CHECK(esp_wifi_start());

        wifi_scan_config_t scan = { .show_hidden = false };
        esp_err_t scan_rc = esp_wifi_scan_start(&scan, true);
        if (scan_rc == ESP_OK) {
            if (esp_wifi_scan_get_ap_num(&n) != ESP_OK || n > 16)
                n = 16;
            if (esp_wifi_scan_get_ap_records(&n, rec) == ESP_OK) {
                for (int i = 0; i < n; i++) {
                    ESP_LOGI(TAG, "scan thay: %s kenh %d rssi %d",
                             (char *)rec[i].ssid, rec[i].primary, rec[i].rssi);
                    if (strcmp((char *)rec[i].ssid, sta_ssid) == 0)
                        ap_chan = rec[i].primary;
                }
            }
            esp_wifi_clear_ap_list();
        } else {
            ESP_LOGW(TAG, "Scan loi %d - AP dung kenh %d", scan_rc, ap_chan);
        }
        ESP_ERROR_CHECK(esp_wifi_stop());
    }

    /* Pha 2: khoi dong APSTA voi kenh AP da chot. */
    wifi_config_t ap_cfg = {
        .ap = {
            .ssid = WIFI_AP_SSID,
            .ssid_len = sizeof(WIFI_AP_SSID) - 1,
            .channel = ap_chan,
            .password = WIFI_AP_PASS,
            .max_connection = 4,
            .authmode = WIFI_AUTH_WPA2_PSK
        }
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    if (have_sta) {
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
        ESP_LOGI(TAG, "STA: ket noi WiFi '%s'", sta_ssid);
    } else {
        ESP_LOGW(TAG, "STA chua cau hinh - mo http://192.168.4.1/config de cai dat");
    }

    ESP_ERROR_CHECK(esp_wifi_start());
    if (have_sta)
        ESP_ERROR_CHECK(esp_wifi_connect());

    ESP_LOGI(TAG, "WiFi AP SSID: %s (kenh %d)", WIFI_AP_SSID, ap_chan);
    ESP_LOGI(TAG, "WebServer: http://192.168.4.1");
}

// Vong lap chinh: cap nhat timer + nang luong
static void tick_task(void *arg)
{
    for (;;) {
        device_tick();
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void app_main(void)
{
    // Khoi tao GPIO
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << LAMP_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };

    ESP_ERROR_CHECK(gpio_config(&io_conf));

    // Khoi tao NVS
    esp_err_t ret = nvs_flash_init();

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }

    ESP_ERROR_CHECK(ret);

    device_init();
    lamp_hw_set(0);

    esp_log_level_set("wifi", ESP_LOG_DEBUG);

    ESP_LOGI(TAG, "Khoi dong he thong dieu khien den");

    wifi_start();

    webserver_start();
    net_start();
    xTaskCreate(tick_task, "tick", 2048, NULL, 4, NULL);
}
