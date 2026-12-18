/*
 * moOde kliens: másodpercenként lekéri a get_currentsong-ot, és
 * elküldi a felülettől kapott parancsokat (/command/?cmd=...).
 * A listákat (sor, rádió, mentett listák) is ez a taszk tölti le.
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
#include "esp_heap_caps.h"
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

typedef enum { M_RAW, M_LIST, M_ACT } mkind_t;
typedef struct {
    uint8_t kind;           /* mkind_t */
    uint8_t sub;            /* M_LIST: list_kind_t, M_ACT: list_act_t */
    char s[150];            /* M_RAW: parancs, M_ACT: név */
} mcmd_t;

static volatile bool s_watch;
static volatile list_kind_t s_watch_kind;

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
    m.kind = M_RAW;
    vsnprintf(m.s, sizeof(m.s), fmt, ap);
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
    char url[640];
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

/* ==================== LISTÁK ==================== */
void moode_list_request(list_kind_t kind)
{
    mcmd_t m = { .kind = M_LIST, .sub = kind };
    if (s_q) {
        xQueueSend(s_q, &m, 0);
    }
}

void moode_list_watch(bool on, list_kind_t kind)
{
    s_watch_kind = kind;
    s_watch = on;
}

void moode_list_action(list_act_t act, const char *name)
{
    mcmd_t m = { .kind = M_ACT, .sub = act };
    strlcpy(m.s, name, sizeof(m.s));
    if (s_q) {
        xQueueSend(s_q, &m, 0);
    }
}

#define LBUF_SIZE (160 * 1024)
static char *s_lbuf;                    /* nagy válaszok (PSRAM) */
static list_item_t *s_litems;          /* a taszk saját listája (PSRAM) */
static int s_q_ver = -1, s_q_song = -2;

/* UTF-8-at nem vág ketté */
static void utf8_copy(char *d, const char *s, size_t cap)
{
    size_t n = strlcpy(d, s, cap);
    if (n >= cap) {
        size_t i = cap - 1;
        while (i > 0 && ((unsigned char)d[i] & 0xC0) == 0x80) {
            i--;
        }
        d[i] = 0;
    }
}

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static unsigned rd_u16(const char *p)
{
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hexv(p[i]);
        if (h < 0) {
            return 0xFFFFFFFF;
        }
        v = v * 16 + h;
    }
    return v;
}

static size_t put_utf8(char *o, unsigned cp)
{
    if (cp < 0x80) { o[0] = cp; return 1; }
    if (cp < 0x800) { o[0] = 0xC0 | (cp >> 6); o[1] = 0x80 | (cp & 0x3F); return 2; }
    if (cp < 0x10000) {
        o[0] = 0xE0 | (cp >> 12); o[1] = 0x80 | ((cp >> 6) & 0x3F); o[2] = 0x80 | (cp & 0x3F);
        return 3;
    }
    o[0] = 0xF0 | (cp >> 18); o[1] = 0x80 | ((cp >> 12) & 0x3F);
    o[2] = 0x80 | ((cp >> 6) & 0x3F); o[3] = 0x80 | (cp & 0x3F);
    return 4;
}

/*
 * A moOde az MPD-válasz sorait így küldi: {"0":"file: ...","1":"Title: ...",...}
 * Ez a függvény a következő értéket (sort) adja vissza JSON-dekódolva.
 * Csonka (túl hosszú) válasznál az utolsó, félbemaradt sort eldobja.
 */
static const char *next_line(const char *p, char *out, size_t cap)
{
    p = strstr(p, "\":\"");
    if (!p) {
        return NULL;
    }
    p += 3;
    size_t o = 0;
    while (*p && *p != '"') {
        unsigned cp;
        if (*p == '\\') {
            p++;
            switch (*p) {
            case 'n': cp = ' '; p++; break;
            case 't': cp = ' '; p++; break;
            case 'r': cp = ' '; p++; break;
            case 'b': case 'f': cp = ' '; p++; break;
            case 'u':
                cp = rd_u16(p + 1);
                if (cp == 0xFFFFFFFF) {
                    return NULL;
                }
                p += 5;
                if (cp >= 0xD800 && cp <= 0xDBFF && p[0] == '\\' && p[1] == 'u') {
                    unsigned lo = rd_u16(p + 2);
                    if (lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        p += 6;
                    }
                }
                break;
            case 0:
                return NULL;
            default:
                cp = (unsigned char)*p++;
                break;
            }
        } else {
            if (o + 1 < cap) {
                out[o++] = *p;
            }
            p++;
            continue;
        }
        char u[4];
        size_t n = put_utf8(u, cp);
        if (o + n < cap) {
            memcpy(out + o, u, n);
            o += n;
        }
    }
    if (*p != '"') {
        return NULL;        /* csonka */
    }
    out[o] = 0;
    return p + 1;
}

/* "Kulcs: érték" -> igaz, ha a kulcs egyezik; *val az értékre mutat */
static bool line_key(const char *line, const char *key, const char **val)
{
    size_t n = strlen(key);
    if (strncmp(line, key, n) == 0 && line[n] == ':' && line[n + 1] == ' ') {
        *val = line + n + 2;
        return true;
    }
    return false;
}

/* MPD-argumentum idézőjelek közt, \ és " kiváltva */
static void mpd_quote(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    if (cap < 3) {
        return;
    }
    out[o++] = '"';
    for (const char *p = in; *p && o + 3 < cap; p++) {
        if (*p == '"' || *p == '\\') {
            out[o++] = '\\';
        }
        out[o++] = *p;
    }
    out[o++] = '"';
    out[o] = 0;
}

static bool send_raw(const char *cmd)
{
    char path[520];
    cmd_path(cmd, path, sizeof(path));
    ESP_LOGI(TAG, "-> %s", cmd);
    return http_get(path, s_buf, sizeof(s_buf)) >= 0 && strstr(s_buf, "ACK") == NULL;
}

/* status: éppen szóló elem (-1: nincs), sorhossz, sor-verzió */
static bool get_status(int *song, int *len, int *ver)
{
    if (http_get("/command/?cmd=status", s_buf, sizeof(s_buf)) < 0) {
        return false;
    }
    *song = -1;
    *len = 0;
    *ver = 0;
    char line[160];
    const char *p = s_buf, *v;
    while ((p = next_line(p, line, sizeof(line))) != NULL) {
        if (line_key(line, "song", &v)) {
            *song = atoi(v);
        } else if (line_key(line, "playlistlength", &v)) {
            *len = atoi(v);
        } else if (line_key(line, "playlist", &v)) {
            *ver = atoi(v);
        }
    }
    return true;
}

static void base_name(const char *path, char *out, size_t cap)
{
    const char *b = strrchr(path, '/');
    utf8_copy(out, b ? b + 1 : path, cap);
    char *dot = strrchr(out, '.');
    if (dot && dot != out) {
        *dot = 0;
    }
}

/* playlistinfo A:B -> elemek hozzáfűzése */
static int parse_queue(const char *buf, list_item_t *it, int n, int max)
{
    char line[300], title[72] = "", name[72] = "", artist[56] = "", album[56] = "", file[160] = "";
    int pos = -1;
    bool have = false;
    const char *p = buf, *v;
    for (;;) {
        p = next_line(p, line, sizeof(line));
        bool is_file = p && line_key(line, "file", &v);
        if ((!p || is_file) && have && n < max) {   /* előző elem lezárása */
            list_item_t *e = &it[n++];
            if (title[0]) {
                utf8_copy(e->name, title, sizeof(e->name));
            } else if (name[0]) {
                utf8_copy(e->name, name, sizeof(e->name));
            } else {
                base_name(file, e->name, sizeof(e->name));
            }
            if (strncmp(file, "http", 4) == 0) {
                utf8_copy(e->sub, name[0] && title[0] ? name : "Webrádió", sizeof(e->sub));
            } else {
                utf8_copy(e->sub, artist[0] ? artist : album, sizeof(e->sub));
            }
            e->pos = pos;
        }
        if (!p) {
            break;
        }
        if (is_file) {
            have = true;
            utf8_copy(file, v, sizeof(file));
            title[0] = name[0] = artist[0] = album[0] = 0;
            pos = -1;
        } else if (line_key(line, "Title", &v)) {
            utf8_copy(title, v, sizeof(title));
        } else if (line_key(line, "Name", &v)) {
            utf8_copy(name, v, sizeof(name));
        } else if (line_key(line, "Artist", &v)) {
            utf8_copy(artist, v, sizeof(artist));
        } else if (line_key(line, "Album", &v)) {
            utf8_copy(album, v, sizeof(album));
        } else if (line_key(line, "Pos", &v)) {
            pos = atoi(v);
        }
    }
    return n;
}

static int cmp_name(const void *a, const void *b)
{
    return strcasecmp(((const list_item_t *)a)->name, ((const list_item_t *)b)->name);
}

static void load_list(list_kind_t kind)
{
    list_data_t d = { .kind = kind, .cur = -1, .items = s_litems };
    char line[300], path[520];
    const char *p, *v;
    if (kind == LIST_QUEUE) {
        int song, len, ver;
        if (get_status(&song, &len, &ver)) {
            d.ok = true;
            d.total = len;
            d.cur = song;
            s_q_ver = ver;
            s_q_song = song;
            /* hosszú sornál az aktuális elem környéke */
            int start = song > 20 ? song - 20 : 0;
            if (len - start < LIST_MAX) {
                start = len > LIST_MAX ? len - LIST_MAX : 0;
            }
            for (int a = start; a < len && d.count < LIST_MAX; a += 50) {
                int b = a + 50;
                if (b > start + LIST_MAX) {
                    b = start + LIST_MAX;
                }
                if (b > len) {
                    b = len;            /* a sor végén túli tartományt az MPD hibának veheti */
                }
                snprintf(line, sizeof(line), "playlistinfo %d:%d", a, b);
                cmd_path(line, path, sizeof(path));
                if (http_get(path, s_lbuf, LBUF_SIZE) < 0) {
                    d.ok = d.count > 0;
                    break;
                }
                d.count = parse_queue(s_lbuf, s_litems, d.count, LIST_MAX);
            }
        }
    } else {
        cmd_path(kind == LIST_RADIO ? "lsinfo RADIO" : "listplaylists", path, sizeof(path));
        if (http_get(path, s_lbuf, LBUF_SIZE) >= 0) {
            d.ok = true;
            p = s_lbuf;
            while ((p = next_line(p, line, sizeof(line))) != NULL && d.count < LIST_MAX) {
                if (!line_key(line, "playlist", &v)) {
                    continue;
                }
                list_item_t *e = &s_litems[d.count++];
                memset(e, 0, sizeof(*e));
                if (kind == LIST_RADIO) {
                    base_name(v, e->name, sizeof(e->name));     /* "RADIO/Név.pls" -> "Név" */
                } else {
                    utf8_copy(e->name, v, sizeof(e->name));
                }
                e->pos = d.count - 1;
            }
            if (kind == LIST_RADIO) {
                qsort(s_litems, d.count, sizeof(list_item_t), cmp_name);
            }
        }
    }
    ESP_LOGI(TAG, "lista %d: %d elem%s", kind, d.count, d.ok ? "" : " (hiba)");
    ui_on_list(&d);
}

static void do_action(list_act_t act, const char *name)
{
    char uri[200], q[220], cmd[300];
    if (act == ACT_RADIO_NEXT || act == ACT_RADIO_NOW) {
        snprintf(uri, sizeof(uri), "RADIO/%s.pls", name);
    } else {
        strlcpy(uri, name, sizeof(uri));
    }
    mpd_quote(uri, q, sizeof(q));
    int song, len, ver;
    if (!get_status(&song, &len, &ver)) {
        return;
    }
    if (act == ACT_PL_NOW) {                    /* sor cseréje */
        send_raw("clear");
        snprintf(cmd, sizeof(cmd), "load %s", q);
        send_raw(cmd);
        send_raw("play 0");
        return;
    }
    bool now = act == ACT_RADIO_NOW;
    if (song >= 0) {                            /* a mostani szám mögé */
        snprintf(cmd, sizeof(cmd), "load %s 0: +0", q);
        if (send_raw(cmd) && now) {
            snprintf(cmd, sizeof(cmd), "play %d", song + 1);
            send_raw(cmd);
        }
    } else {                                    /* nincs aktuális elem: a végére, és indul */
        snprintf(cmd, sizeof(cmd), "load %s", q);
        if (send_raw(cmd) && (now || act == ACT_RADIO_NEXT || act == ACT_PL_NEXT)) {
            snprintf(cmd, sizeof(cmd), "play %d", len);
            send_raw(cmd);
        }
    }
}

/* nyitott sor-listánál: változott-e a sor vagy az aktuális elem */
static void watch_queue(void)
{
    int song, len, ver;
    if (!get_status(&song, &len, &ver)) {
        return;
    }
    if (ver != s_q_ver) {
        load_list(LIST_QUEUE);
    } else if (song != s_q_song) {
        s_q_song = song;
        ui_on_queue_cur(song);
    }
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
            do {    /* minden várakozó parancsot elküldünk, utána frissítünk */
                if (m.kind == M_LIST) {
                    load_list((list_kind_t)m.sub);
                } else if (m.kind == M_ACT) {
                    do_action((list_act_t)m.sub, m.s);
                } else if (m.s[0]) {        /* üres: ébresztő jelzés */
                    send_raw(m.s);
                }
            } while (xQueueReceive(s_q, &m, 0) == pdTRUE);
        } else if (!s_active) {
            continue;
        }
        if (moode_poll()) {
            fails = 0;
            if (s_watch && s_watch_kind == LIST_QUEUE) {
                watch_queue();
            }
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
    s_lbuf = heap_caps_malloc(LBUF_SIZE, MALLOC_CAP_SPIRAM);
    s_litems = heap_caps_calloc(LIST_MAX, sizeof(list_item_t), MALLOC_CAP_SPIRAM);
    xTaskCreate(moode_task, "moode", 8192, NULL, 4, NULL);
}
