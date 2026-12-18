#include <string.h>
#include "nvs.h"
#include "esp_log.h"
#include "app.h"

app_cfg_t g_cfg;
static const char *NS = "moode_rc";

static void get_str(nvs_handle_t h, const char *key, char *dst, size_t cap)
{
    size_t len = cap;
    if (nvs_get_str(h, key, dst, &len) != ESP_OK) {
        dst[0] = 0;
    }
}

void settings_load(void)
{
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.scr = 1;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        get_str(h, "ssid", g_cfg.ssid, sizeof(g_cfg.ssid));
        get_str(h, "pass", g_cfg.pass, sizeof(g_cfg.pass));
        get_str(h, "host", g_cfg.host, sizeof(g_cfg.host));
        if (nvs_get_u8(h, "scr", &g_cfg.scr) != ESP_OK) {
            g_cfg.scr = 1;
        }
        nvs_close(h);
    }
    if (!g_cfg.host[0]) {
        strcpy(g_cfg.host, "moode.local");
    }
    ESP_LOGI("settings", "Wi-Fi: '%s', moOde: '%s'", g_cfg.ssid, g_cfg.host);
}

void settings_save(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_str(h, "ssid", g_cfg.ssid);
    nvs_set_str(h, "pass", g_cfg.pass);
    nvs_set_str(h, "host", g_cfg.host);
    nvs_set_u8(h, "scr", g_cfg.scr);
    nvs_commit(h);
    nvs_close(h);
}
