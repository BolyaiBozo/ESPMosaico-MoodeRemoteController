/*
 * moOde kliens: másodpercenként lekéri a get_currentsong-ot, és
 * elküldi a felülettől kapott parancsokat (/command/?cmd=...).
 */
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <strings.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_http_client.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "mdns.h"
#include "cJSON.h"
#include "app.h"

static const char *TAG = "moode";
static QueueHandle_t s_q;
static char s_ip[48];
static volatile bool s_rehost = true;
static volatile bool s_playing;
static volatile bool s_active = true;
static char s_last_cover[256] = "\x01";

typedef struct { char cmd[64]; } mcmd_t;

void moode_set_active(bool active)
{
    s_active = active;
    if (active) {
        moode_cmd("%s", "");    /* üres parancs: azonnali frissítés ébredéskor */
    }
}

bool moode_is_playing(void)
{
    return s_playing;
}

const char *moode_ip(void)
{
    return s_ip;
}

void moode_rehost(void)
{
    s_ip[0] = 0;
    s_rehost = true;
}

void moode_cmd(const char *fmt, ...)
{
    mcmd_t m;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m.cmd, sizeof(m.cmd), fmt, ap);
    va_end(ap);
    if (s_q) {
        xQueueSend(s_q, &m, 0);
    }
}

/* "moode.local" -> mDNS, minden más -> ahogy van (IP vagy DNS-név) */
static bool resolve(void)
{
    const char *h = g_cfg.host;
    size_t n = strlen(h);
    if (n > 6 && strcasecmp(h + n - 6, ".local") == 0) {
        char name[64];
        memcpy(name, h, n - 6);
        name[n - 6] = 0;
        esp_ip4_addr_t a = { 0 };
        if (mdns_query_a(name, 3000, &a) != ESP_OK || a.addr == 0) {
            ESP_LOGW(TAG, "%s nem található mDNS-sel", h);
            return false;
        }
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&a));
    } else {
        strlcpy(s_ip, h, sizeof(s_ip));
    }
    ESP_LOGI(TAG, "moOde: %s -> %s", h, s_ip);
    return true;
}

static int http_get(const char *path, char *buf, int cap)
{
    char url[300];
    snprintf(url, sizeof(url), "http://%s%s", s_ip, path);
    esp_http_client_config_t c = { .url = url, .timeout_ms = 2500 };
    esp_http_client_handle_t cl = esp_http_client_init(&c);
    if (!cl) {
        return -1;
    }
    int total = -1;
    if (esp_http_client_open(cl, 0) == ESP_OK) {
        esp_http_client_fetch_headers(cl);
        int status = esp_http_client_get_status_code(cl);
        total = 0;
        int r;
        while (total < cap - 1 && (r = esp_http_client_read(cl, buf + total, cap - 1 - total)) > 0) {
            total += r;
        }
        buf[total] = 0;
        if (status != 200) {
            total = -1;
        }
    }
    esp_http_client_close(cl);
    esp_http_client_cleanup(cl);
    return total;
}

/* parancs -> URL-kódolt /command/?cmd=... */
static void cmd_path(const char *cmd, char *out, size_t cap)
{
    size_t o = strlcpy(out, "/command/?cmd=", cap);
    for (const char *p = cmd; *p && o + 4 < cap; p++) {
        unsigned char ch = (unsigned char)*p;
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                ch == '-' || ch == '_' || ch == '.') {
            out[o++] = ch;
        } else {
            o += snprintf(out + o, cap - o, "%%%02X", ch);
        }
    }
    out[o] = 0;
}

static void jstr(cJSON *o, const char *k, char *d, size_t n)
{
    cJSON *i = cJSON_GetObjectItem(o, k);
    if (cJSON_IsString(i) && i->valuestring) {
        strlcpy(d, i->valuestring, n);
    } else {
        d[0] = 0;
    }
}

/* a moOde HTML-kódolva küldi a különleges karaktereket: "Sweat &amp; Tears" */
static void html_unescape(char *s)
{
    static const struct { const char *e; char c; } t[] = {
        { "&amp;", '&' }, { "&quot;", '"' }, { "&#039;", '\'' }, { "&#39;", '\'' },
        { "&apos;", '\'' }, { "&lt;", '<' }, { "&gt;", '>' },
    };
    char *r = s, *w = s;
    while (*r) {
        bool hit = false;
        if (*r == '&') {
            for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
                size_t n = strlen(t[i].e);
                if (strncmp(r, t[i].e, n) == 0) {
                    *w++ = t[i].c;
                    r += n;
                    hit = true;
                    break;
                }
            }
        }
        if (!hit) {
            *w++ = *r++;
        }
    }
    *w = 0;
}

static int jint(cJSON *o, const char *k)
{
    cJSON *i = cJSON_GetObjectItem(o, k);
    if (cJSON_IsNumber(i)) {
        return i->valueint;
    }
    if (cJSON_IsString(i) && i->valuestring) {
        return atoi(i->valuestring);
    }
    return 0;
}

static char s_buf[6144];

static bool moode_poll(void)
{
    if (http_get("/command/?cmd=get_currentsong", s_buf, sizeof(s_buf)) < 0) {
        return false;
    }
    cJSON *j = cJSON_Parse(s_buf);
    if (!j) {
        return false;
    }
    moode_state_t st = { 0 };
    st.reachable = true;
    jstr(j, "title", st.title, sizeof(st.title));
    jstr(j, "artist", st.artist, sizeof(st.artist));
    jstr(j, "album", st.album, sizeof(st.album));
    html_unescape(st.title);
    html_unescape(st.artist);
    html_unescape(st.album);
    jstr(j, "file", st.file, sizeof(st.file));
    jstr(j, "coverurl", st.coverurl, sizeof(st.coverurl));
    jstr(j, "encoded", st.encoded, sizeof(st.encoded));
    jstr(j, "bitrate", st.bitrate, sizeof(st.bitrate));
    jstr(j, "state", st.state, sizeof(st.state));
    st.volume = jint(j, "volume");
    st.mute = jint(j, "mute") != 0;
    st.elapsed = jint(j, "elapsed");
    st.duration = jint(j, "duration");
    st.is_radio = st.duration == 0 &&
                  (strcmp(st.artist, "Radio station") == 0 || strncmp(st.file, "http", 4) == 0);
    cJSON_Delete(j);
    s_playing = strcmp(st.state, "play") == 0;
    if (strcmp(st.coverurl, s_last_cover) != 0) {      /* új borító */
        strlcpy(s_last_cover, st.coverurl, sizeof(s_last_cover));
        cover_request(st.coverurl);
    }
    ui_on_moode_state(&st);
    return true;
}

static void moode_task(void *arg)
{
    ESP_ERROR_CHECK(mdns_init());
    int fails = 0;
    for (;;) {
        if (wifi_mgr_state() != WIFI_ST_CONNECTED) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        if (s_rehost) {
            if (resolve()) {
                s_rehost = false;
                fails = 0;
                s_last_cover[0] = 1;    /* új IP: a borítót is újra letöltjük */
                s_last_cover[1] = 0;
            } else {
                moode_state_t st = { .reachable = false };
                ui_on_moode_state(&st);
                vTaskDelay(pdMS_TO_TICKS(3000));
                continue;
            }
        }
        mcmd_t m;
        /* kikapcsolt kijelzőnél nem kérdezünk le: csak parancsra vagy ébredésre futunk */
        TickType_t wait = s_active ? pdMS_TO_TICKS(1000) : pdMS_TO_TICKS(60000);
        bool got = xQueueReceive(s_q, &m, wait) == pdTRUE;
        if (got) {
            char path[160];
            do {    /* minden várakozó parancsot elküldünk, utána frissítünk */
                if (!m.cmd[0]) {
                    continue;       /* ébresztő jelzés */
                }
                cmd_path(m.cmd, path, sizeof(path));
                ESP_LOGI(TAG, "-> %s", m.cmd);
                http_get(path, s_buf, sizeof(s_buf));
            } while (xQueueReceive(s_q, &m, 0) == pdTRUE);
        } else if (!s_active) {
            continue;
        }
        if (moode_poll()) {
            fails = 0;
        } else if (++fails >= 3) {
            moode_state_t st = { .reachable = false };
            ui_on_moode_state(&st);
            s_rehost = true;    /* lehet, hogy új IP-t kapott */
        }
    }
}

void moode_start(void)
{
    s_q = xQueueCreate(8, sizeof(mcmd_t));
    xTaskCreate(moode_task, "moode", 8192, NULL, 4, NULL);
}
