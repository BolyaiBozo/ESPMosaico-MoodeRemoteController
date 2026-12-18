/*
 * Wi-Fi: csatlakozás a mentett hálózathoz, automatikus újrapróbálás,
 * hálózatkeresés a beállító képernyőhöz.
 */
#include <string.h>
#include <stdlib.h>
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "app.h"

static const char *TAG = "wifi";
static volatile wifi_st_t s_state = WIFI_ST_IDLE;
static volatile bool s_scanning;
static int s_retry;
static esp_timer_handle_t s_retry_timer;

#define FAIL_AFTER_RETRIES 10      /* kb. 30 mp után kérjük a beállítást */

static void set_state(wifi_st_t st)
{
    s_state = st;
    ui_on_wifi_state(st);
}

static void retry_cb(void *arg)
{
    if (g_cfg.ssid[0] && !s_scanning && s_state != WIFI_ST_CONNECTED) {
        esp_wifi_connect();
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (g_cfg.ssid[0]) {
            set_state(WIFI_ST_CONNECTING);
            esp_wifi_connect();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_scanning) {
            return;
        }
        s_retry++;
        if (s_retry >= FAIL_AFTER_RETRIES) {
            if (s_state != WIFI_ST_FAILED) {
                set_state(WIFI_ST_FAILED);
            }
        } else if (s_state != WIFI_ST_CONNECTING) {
            set_state(WIFI_ST_CONNECTING);
        }
        /* a háttérben tovább próbálkozunk: ha a router csak újraindult, visszajön */
        esp_timer_stop(s_retry_timer);
        esp_timer_start_once(s_retry_timer, (s_retry < FAIL_AFTER_RETRIES ? 3 : 10) * 1000000ULL);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "Csatlakozva, IP: " IPSTR, IP2STR(&ev->ip_info.ip));
        s_retry = 0;
        set_state(WIFI_ST_CONNECTED);
    }
}

static void apply_config(void)
{
    wifi_config_t wc = { 0 };
    strlcpy((char *)wc.sta.ssid, g_cfg.ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, g_cfg.pass, sizeof(wc.sta.password));
    esp_wifi_set_config(WIFI_IF_STA, &wc);
}

void wifi_mgr_init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(netif, "moode-tavvezerlo");

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));

    const esp_timer_create_args_t ta = { .callback = retry_cb, .name = "wifi_retry" };
    ESP_ERROR_CHECK(esp_timer_create(&ta, &s_retry_timer));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    if (g_cfg.ssid[0]) {
        apply_config();
    }
    ESP_ERROR_CHECK(esp_wifi_start());
}

void wifi_mgr_connect(const char *ssid, const char *pass)
{
    strlcpy(g_cfg.ssid, ssid, sizeof(g_cfg.ssid));
    strlcpy(g_cfg.pass, pass ? pass : "", sizeof(g_cfg.pass));
    settings_save();
    s_retry = 0;
    esp_timer_stop(s_retry_timer);
    set_state(WIFI_ST_CONNECTING);
    esp_wifi_disconnect();
    apply_config();
    esp_wifi_connect();
}

wifi_st_t wifi_mgr_state(void)
{
    return s_state;
}

int8_t wifi_mgr_rssi(void)
{
    wifi_ap_record_t ap;
    if (s_state == WIFI_ST_CONNECTED && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        return ap.rssi;
    }
    return 0;
}

static int cmp_rssi(const void *a, const void *b)
{
    return ((const wifi_net_t *)b)->rssi - ((const wifi_net_t *)a)->rssi;
}

int wifi_mgr_scan(wifi_net_t *out, int max)
{
    s_scanning = true;
    if (s_state != WIFI_ST_CONNECTED) {
        esp_timer_stop(s_retry_timer);
        esp_wifi_disconnect();      /* csatlakozási kísérlet közben nem lehet keresni */
    }
    wifi_scan_config_t sc = { .show_hidden = false };
    int n = 0;
    if (esp_wifi_scan_start(&sc, true) == ESP_OK) {
        uint16_t num = 0;
        esp_wifi_scan_get_ap_num(&num);
        if (num > 40) {
            num = 40;
        }
        wifi_ap_record_t *recs = calloc(num ? num : 1, sizeof(wifi_ap_record_t));
        if (recs && esp_wifi_scan_get_ap_records(&num, recs) == ESP_OK) {
            for (int i = 0; i < num && n < max; i++) {
                const char *ssid = (const char *)recs[i].ssid;
                if (!ssid[0]) {
                    continue;
                }
                bool dup = false;   /* ugyanaz a név több routerről: az erősebb marad */
                for (int k = 0; k < n; k++) {
                    if (strcmp(out[k].ssid, ssid) == 0) {
                        if (recs[i].rssi > out[k].rssi) {
                            out[k].rssi = recs[i].rssi;
                        }
                        dup = true;
                        break;
                    }
                }
                if (dup) {
                    continue;
                }
                strlcpy(out[n].ssid, ssid, sizeof(out[n].ssid));
                out[n].rssi = recs[i].rssi;
                out[n].secure = recs[i].authmode != WIFI_AUTH_OPEN;
                n++;
            }
        }
        free(recs);
    }
    qsort(out, n, sizeof(wifi_net_t), cmp_rssi);
    s_scanning = false;
    if (s_state != WIFI_ST_CONNECTED && g_cfg.ssid[0]) {
        esp_wifi_connect();
    }
    return n;
}

/* kikapcsolt kijelzőnél a rádió ritkábban ébred (kisebb fogyasztás, lassabb válasz) */
void wifi_mgr_power_save(bool on)
{
    esp_wifi_set_ps(on ? WIFI_PS_MAX_MODEM : WIFI_PS_MIN_MODEM);
}
