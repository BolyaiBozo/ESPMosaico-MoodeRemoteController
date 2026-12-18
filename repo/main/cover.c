/*
 * Borítókép: letöltés a moOde-ról, JPEG-dekódolás, 200x200-as kör alakú
 * borító és egy elmosott, sötétített 480x480-as háttér készítése.
 * Saját taszkban fut, hogy a lekérdezést ne lassítsa.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "jpeg_decoder.h"
#include "app.h"

static const char *TAG = "cover";

#define COVER_PX   200
#define BG_PX      480
#define SMALL_PX   24          /* ebből nagyítunk fel: ez adja az elmosást */
#define MAX_JPEG   (2 * 1024 * 1024)

typedef struct {
    uint16_t *cover;
    uint16_t *bg;
    lv_image_dsc_t dcover;
    lv_image_dsc_t dbg;
} cover_set_t;

typedef struct { char url[256]; } curl_t;

static cover_set_t s_sets[2];
static int s_next;
static QueueHandle_t s_q;
static uint8_t *s_jpg;

void cover_request(const char *coverurl)
{
    curl_t c;
    strlcpy(c.url, coverurl ? coverurl : "", sizeof(c.url));
    if (s_q) {
        xQueueOverwrite(s_q, &c);        /* csak a legutolsó kérés számít */
    }
}

/* moOde coverurl -> elérési út: "/coverart.php/..." marad, "imagesw%2F..." -> "/imagesw/..." */
static void make_path(const char *u, char *out, size_t cap)
{
    if (u[0] == '/') {
        strlcpy(out, u, cap);
        return;
    }
    size_t o = 0;
    out[o++] = '/';
    for (const char *p = u; *p && o + 1 < cap; p++) {
        if (p[0] == '%' && p[1] == '2' && (p[2] == 'F' || p[2] == 'f')) {
            out[o++] = '/';
            p += 2;
        } else {
            out[o++] = *p;
        }
    }
    out[o] = 0;
}

static int download(const char *path)
{
    char url[400];
    snprintf(url, sizeof(url), "http://%s%s", moode_ip(), path);
    esp_http_client_config_t c = { .url = url, .timeout_ms = 5000, .max_redirection_count = 3 };
    esp_http_client_handle_t cl = esp_http_client_init(&c);
    if (!cl) {
        return -1;
    }
    int total = -1;
    if (esp_http_client_open(cl, 0) == ESP_OK) {
        esp_http_client_fetch_headers(cl);
        int status = esp_http_client_get_status_code(cl);
        if (status == 200) {
            total = 0;
            int r;
            while (total < MAX_JPEG && (r = esp_http_client_read(cl, (char *)s_jpg + total, MAX_JPEG - total)) > 0) {
                total += r;
            }
        } else {
            ESP_LOGW(TAG, "HTTP %d: %s", status, path);
        }
    }
    esp_http_client_close(cl);
    esp_http_client_cleanup(cl);
    return total;
}

static inline uint16_t rgb565(int r, int g, int b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static bool ensure_set(cover_set_t *s)
{
    if (!s->cover) {
        s->cover = heap_caps_malloc(COVER_PX * COVER_PX * 2, MALLOC_CAP_SPIRAM);
        s->bg = heap_caps_malloc(BG_PX * BG_PX * 2, MALLOC_CAP_SPIRAM);
    }
    if (!s->cover || !s->bg) {
        return false;
    }
    lv_image_dsc_t *d = &s->dcover;
    memset(d, 0, sizeof(*d));
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565;
    d->header.w = COVER_PX;
    d->header.h = COVER_PX;
    d->header.stride = COVER_PX * 2;
    d->data_size = COVER_PX * COVER_PX * 2;
    d->data = (const uint8_t *)s->cover;
    d = &s->dbg;
    memset(d, 0, sizeof(*d));
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565;
    d->header.w = BG_PX;
    d->header.h = BG_PX;
    d->header.stride = BG_PX * 2;
    d->data_size = BG_PX * BG_PX * 2;
    d->data = (const uint8_t *)s->bg;
    return true;
}

/* rgb: W x H x 3 (R,G,B). Középről négyzetre vágjuk. */
static void build_images(const uint8_t *rgb, int W, int H, cover_set_t *s)
{
    int side = W < H ? W : H;
    int x0 = (W - side) / 2, y0 = (H - side) / 2;

    /* 200x200 borító (legközelebbi pont; a dekóder már közel ekkorára kicsinyített) */
    for (int y = 0; y < COVER_PX; y++) {
        int sy = y0 + y * side / COVER_PX;
        const uint8_t *row = rgb + (size_t)sy * W * 3;
        for (int x = 0; x < COVER_PX; x++) {
            const uint8_t *p = row + (size_t)(x0 + x * side / COVER_PX) * 3;
            s->cover[y * COVER_PX + x] = rgb565(p[0], p[1], p[2]);
        }
    }

    /* 24x24 átlagolt kicsinyítés */
    static float small[SMALL_PX][SMALL_PX][3];
    for (int by = 0; by < SMALL_PX; by++) {
        for (int bx = 0; bx < SMALL_PX; bx++) {
            int sx0 = x0 + bx * side / SMALL_PX, sx1 = x0 + (bx + 1) * side / SMALL_PX;
            int sy0 = y0 + by * side / SMALL_PX, sy1 = y0 + (by + 1) * side / SMALL_PX;
            int step = (sx1 - sx0) / 6 + 1;
            float acc[3] = { 0 };
            int n = 0;
            for (int yy = sy0; yy < sy1; yy += step) {
                for (int xx = sx0; xx < sx1; xx += step) {
                    const uint8_t *p = rgb + ((size_t)yy * W + xx) * 3;
                    acc[0] += p[0];
                    acc[1] += p[1];
                    acc[2] += p[2];
                    n++;
                }
            }
            for (int c = 0; c < 3; c++) {
                small[by][bx][c] = n ? acc[c] / n : 0;
            }
        }
    }

    /* felnagyítás 480x480-ra (bilineáris = elmosott), sötétítés + szélek felé vignetta */
    const float scale = (float)(SMALL_PX - 1) / (BG_PX - 1);
    for (int y = 0; y < BG_PX; y++) {
        float fy = y * scale;
        int iy = (int)fy;
        int iy1 = iy + 1 < SMALL_PX ? iy + 1 : iy;
        float ty = fy - iy;
        float dy = (y - BG_PX / 2) / (float)(BG_PX / 2);
        for (int x = 0; x < BG_PX; x++) {
            float fx = x * scale;
            int ix = (int)fx;
            int ix1 = ix + 1 < SMALL_PX ? ix + 1 : ix;
            float tx = fx - ix;
            float dx = (x - BG_PX / 2) / (float)(BG_PX / 2);
            float d2 = dx * dx + dy * dy;                   /* 0 középen, ~2 a sarkokban */
            float k = 0.55f - 0.25f * d2;                   /* sötétítés: középen 55 %, a sarok felé fekete */
            if (k < 0) {
                k = 0;
            }
            int c3[3];
            for (int c = 0; c < 3; c++) {
                float a = small[iy][ix][c] * (1 - tx) + small[iy][ix1][c] * tx;
                float b = small[iy1][ix][c] * (1 - tx) + small[iy1][ix1][c] * tx;
                c3[c] = (int)((a * (1 - ty) + b * ty) * k);
            }
            s->bg[y * BG_PX + x] = rgb565(c3[0], c3[1], c3[2]);
        }
    }
}

static void cover_task(void *arg)
{
    s_jpg = heap_caps_malloc(MAX_JPEG, MALLOC_CAP_SPIRAM);
    if (!s_jpg) {
        ESP_LOGE(TAG, "nincs memória");
        vTaskDelete(NULL);
    }
    curl_t req;
    for (;;) {
        xQueueReceive(s_q, &req, portMAX_DELAY);
        if (!req.url[0]) {
            ui_on_cover(NULL, NULL);
            continue;
        }
        char path[300];
        make_path(req.url, path, sizeof(path));
        int len = download(path);
        if (len < 4) {
            ui_on_cover(NULL, NULL);
            continue;
        }
        if (!(s_jpg[0] == 0xFF && s_jpg[1] == 0xD8)) {
            ESP_LOGW(TAG, "nem JPEG (pl. PNG), most nem tudom megjeleníteni: %s", path);
            ui_on_cover(NULL, NULL);
            continue;
        }

        esp_jpeg_image_cfg_t cfg = {
            .indata = s_jpg,
            .indata_size = len,
            .out_format = JPEG_IMAGE_FORMAT_RGB888,
            .out_scale = JPEG_IMAGE_SCALE_0,
        };
        esp_jpeg_image_output_t info;
        if (esp_jpeg_get_image_info(&cfg, &info) != ESP_OK || info.width == 0) {
            ui_on_cover(NULL, NULL);
            continue;
        }
        /* a dekóder 1/2, 1/4, 1/8 arányban tud kicsinyíteni: a legkisebb, ami még >= 200 px */
        static const esp_jpeg_image_scale_t scales[] = {
            JPEG_IMAGE_SCALE_0, JPEG_IMAGE_SCALE_1_2, JPEG_IMAGE_SCALE_1_4, JPEG_IMAGE_SCALE_1_8
        };
        int sc = 0;
        while (sc < 3 && (info.width >> (sc + 1)) >= COVER_PX && (info.height >> (sc + 1)) >= COVER_PX) {
            sc++;
        }
        int W = info.width >> sc, H = info.height >> sc;
        size_t outsz = (size_t)(W + 16) * (H + 16) * 3;
        uint8_t *rgb = heap_caps_malloc(outsz, MALLOC_CAP_SPIRAM);
        if (!rgb) {
            ui_on_cover(NULL, NULL);
            continue;
        }
        cfg.outbuf = rgb;
        cfg.outbuf_size = outsz;
        cfg.out_scale = scales[sc];
        esp_jpeg_image_output_t out;
        if (esp_jpeg_decode(&cfg, &out) == ESP_OK) {
            cover_set_t *s = &s_sets[s_next];
            if (ensure_set(s)) {
                build_images(rgb, out.width, out.height, s);
                ui_on_cover(&s->dcover, &s->dbg);
                s_next ^= 1;
                ESP_LOGI(TAG, "borító: %dx%d (%d. kicsinyítés)", out.width, out.height, sc);
            }
        } else {
            ESP_LOGW(TAG, "JPEG-dekódolási hiba");
            ui_on_cover(NULL, NULL);
        }
        free(rgb);
    }
}

void cover_start(void)
{
    s_q = xQueueCreate(1, sizeof(curl_t));
    xTaskCreate(cover_task, "cover", 6144, NULL, 3, NULL);
}
