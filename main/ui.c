/*
 * Felület: induló képernyő, lejátszó, lista (sor / rádió / mentett listák),
 * beállítások, Wi-Fi-lista, billentyűzet, moOde-cím.
 *
 * Szálkezelés: a Wi-Fi- és moOde-taszkok csak "postázzák" az állapotot
 * (ui_on_wifi_state / ui_on_moode_state), az LVGL-objektumokat kizárólag
 * az LVGL taszkban futó időzítő (apply_timer) módosítja. Így nincs
 * keresztbe zárolás.
 */
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "bsp/esp_mosaico.h"
#include "app.h"

/* ---------- színek, méretek ---------- */
#define C_BG      0x000000
#define C_AMBER   0xFFB547
#define C_WHITE   0xF2F4F7
#define C_DIM     0x9AA0A8
#define C_TRACK   0x262626
#define C_ROW     0x141518
#define C_KEY     0x2A2C31
#define C_MUTED   0x7A8190

#define CX 240
#define CY 240
#define R_COVER 100
#define R_SEEK_MAX 147

/* ---------- betűk ---------- */
extern const uint8_t ttf_start[] asm("_binary_inter_sb_ttf_start");
extern const uint8_t ttf_end[]   asm("_binary_inter_sb_ttf_end");
static lv_font_t *f13, *f15, *f20, *f22, *f26, *f60;

static lv_font_t *mk_font(int px, const lv_font_t *fallback)
{
    lv_font_t *f = lv_tiny_ttf_create_data(ttf_start, ttf_end - ttf_start, px);
    if (!f) {
        return (lv_font_t *)fallback;
    }
    f->fallback = fallback;     /* LVGL-ikonok (LV_SYMBOL_*) a Montserratból jönnek */
    return f;
}

/* ---------- rezgés ---------- */
static esp_timer_handle_t s_hap_timer;
static void hap_off(void *a)
{
    bsp_motor_set(false);
}
void haptic(int ms)
{
    bsp_motor_set(true);
    esp_timer_stop(s_hap_timer);
    esp_timer_start_once(s_hap_timer, (uint64_t)ms * 1000);
}

/* ---------- postázott állapot ---------- */
static SemaphoreHandle_t s_mx;
static moode_state_t s_pending;
static volatile bool s_pending_dirty;
static volatile wifi_st_t s_wifi_pending = WIFI_ST_IDLE;
static volatile bool s_wifi_dirty;
static const lv_image_dsc_t *s_cov_pending, *s_bg_pending;
static volatile bool s_cov_dirty;

void ui_on_wifi_state(wifi_st_t st)
{
    s_wifi_pending = st;
    s_wifi_dirty = true;
}

void ui_on_moode_state(const moode_state_t *s)
{
    if (!s_mx) {
        return;
    }
    xSemaphoreTake(s_mx, portMAX_DELAY);
    s_pending = *s;
    s_pending_dirty = true;
    xSemaphoreGive(s_mx);
}

void ui_on_cover(const lv_image_dsc_t *cover, const lv_image_dsc_t *bg)
{
    if (!s_mx) {
        return;
    }
    xSemaphoreTake(s_mx, portMAX_DELAY);
    s_cov_pending = cover;
    s_bg_pending = bg;
    s_cov_dirty = true;
    xSemaphoreGive(s_mx);
}

/* listák: a moOde-taszk tölti (s_lp), a felület ebből másol (s_lv) */
static list_data_t s_lp, s_lv;
static volatile bool s_list_dirty;
static volatile int s_qcur_pending;
static volatile bool s_qcur_dirty;

static void list_copy(list_data_t *dst, const list_data_t *src)
{
    list_item_t *keep = dst->items;
    *dst = *src;
    dst->items = keep;
    if (src->count > 0 && keep && src->items) {
        memcpy(keep, src->items, sizeof(list_item_t) * src->count);
    }
}

void ui_on_list(const list_data_t *d)
{
    if (!s_mx || !s_lp.items) {
        return;
    }
    xSemaphoreTake(s_mx, portMAX_DELAY);
    list_copy(&s_lp, d);
    s_list_dirty = true;
    xSemaphoreGive(s_mx);
}

void ui_on_queue_cur(int cur)
{
    s_qcur_pending = cur;
    s_qcur_dirty = true;
}

/* ---------- energiagazdálkodás ---------- */
typedef struct { uint32_t dim_ms, off_ms; const char *label; } scr_preset_t;
static const scr_preset_t SCR_PRESETS[] = {
    { 10000,  20000,  "Sötétítés 10 mp, kikapcsolás 20 mp" },
    { 15000,  30000,  "Sötétítés 15 mp, kikapcsolás 30 mp" },
    { 30000,  60000,  "Sötétítés 30 mp, kikapcsolás 1 perc" },
    { 60000,  120000, "Sötétítés 1 perc, kikapcsolás 2 perc" },
    { 0,      0,      "Mindig bekapcsolva" },
};
#define SCR_PRESET_COUNT (sizeof(SCR_PRESETS) / sizeof(SCR_PRESETS[0]))
#define BRIGHT_ON  80
#define BRIGHT_DIM 15

typedef enum { PWR_ON, PWR_DIM, PWR_OFF } pwr_t;
static pwr_t s_pwr = PWR_ON;
static volatile bool s_wake_req, s_sleep_req;
static lv_obj_t *s_shield;          /* kikapcsolt kijelzőnél elnyeli az ébresztő érintést */

void ui_request_wake(void)
{
    s_wake_req = true;
}
void ui_request_sleep(void)
{
    s_sleep_req = true;
}
bool ui_screen_is_on(void)
{
    return s_pwr != PWR_OFF;
}

/* ---------- képernyők ---------- */
static lv_obj_t *scr_splash, *scr_main, *scr_settings, *scr_wifi, *scr_kb, *scr_moode, *scr_list;

/* induló */
static lv_obj_t *sp_status, *sp_sub;
/* lejátszó */
static lv_obj_t *arc_pos, *arc_vol, *cover, *cover_icon, *btn_play, *lbl_play;
static lv_obj_t *img_bg, *img_cover;
static lv_obj_t *lbl_title, *lbl_artist, *lbl_vol, *lbl_time, *lbl_live, *btn_mute;
static lv_obj_t *ov_box, *ov_cap, *ov_val, *ov_sub, *toast;
/* lista */
static lv_obj_t *ls_title, *ls_tabs[3], *ls_list, *ls_info;
static lv_obj_t *s_qrows[LIST_MAX];      /* sor: elemindex -> sor-gomb (kiemeléshez) */
static list_kind_t s_tab = LIST_QUEUE;
/* beállítások */
static lv_obj_t *set_wifi_sub, *set_moode_sub, *set_scr_sub, *set_footer;
/* wifi lista */
static lv_obj_t *wifi_list, *wifi_info;
/* billentyűzet */
static lv_obj_t *kb_cap, *kb_name, *kb_ta, *kb_kb, *kb_eye_lbl;
typedef void (*kb_done_cb_t)(const char *text);
static kb_done_cb_t s_kb_done;
static lv_obj_t *s_kb_back_to;
static char s_kb_ssid[33];
/* moOde */
static lv_obj_t *mo_host, *mo_ip;

static moode_state_t S;             /* utolsó ismert állapot */
static bool s_have_state;
static uint32_t s_state_tick;
static bool s_auto_wifi_shown;

/* húzás */
typedef enum { DRAG_NONE, DRAG_PLAY, DRAG_SEEK, DRAG_VOL, DRAG_LIST } drag_t;
static drag_t s_drag;
static int s_drag_val, s_vol_sent = -1;
static uint32_t s_vol_send_tick, s_drag_end_tick;
static bool s_overlay_on;

/* ---------- segédfüggvények ---------- */
static void fmt_time(int s, char *out, size_t n)
{
    if (s < 0) {
        s = 0;
    }
    snprintf(out, n, "%d:%02d", s / 60, s % 60);
}

static lv_obj_t *mk_screen(void)
{
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    return s;
}

static lv_obj_t *mk_label(lv_obj_t *p, const lv_font_t *f, uint32_t color, const char *txt)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, txt);
    return l;
}

static lv_obj_t *round_btn(lv_obj_t *p, int x, int y, int d, const char *sym,
                           lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_button_create(p);
    lv_obj_set_size(b, d, d);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(b, 20, 0);
    lv_obj_set_style_bg_opa(b, 70, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(b, 46, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(C_WHITE), 0);
    lv_label_set_text(l, sym);
    lv_obj_center(l);
    if (cb) {
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    }
    return b;
}

static void go_screen(lv_obj_t *s)
{
    lv_screen_load(s);
}

static lv_obj_t *header(lv_obj_t *scr, const char *title, lv_event_cb_t back_cb)
{
    round_btn(scr, 12, 12, 72, LV_SYMBOL_LEFT, back_cb, NULL);
    lv_obj_t *t = mk_label(scr, f22, C_WHITE, title);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 34);
    return t;
}

static lv_obj_t *row_btn(lv_obj_t *p, int y, int h, const char *title, lv_obj_t **sub_out,
                         lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(p);
    lv_obj_set_size(b, 416, h);
    lv_obj_set_pos(b, 32, y);
    lv_obj_set_style_radius(b, 22, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_ROW), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x2A2C31), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, 20, 0);
    lv_obj_t *t = mk_label(b, f20, C_WHITE, title);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 0, sub_out ? -12 : 0);
    if (sub_out) {
        *sub_out = mk_label(b, f15, C_DIM, "");
        lv_obj_set_width(*sub_out, 340);
        lv_label_set_long_mode(*sub_out, LV_LABEL_LONG_DOT);
        lv_obj_align(*sub_out, LV_ALIGN_LEFT_MID, 0, 14);
    }
    lv_obj_t *chev = mk_label(b, &lv_font_montserrat_20, C_DIM, LV_SYMBOL_RIGHT);
    lv_obj_align(chev, LV_ALIGN_RIGHT_MID, 0, 0);
    if (cb) {
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    }
    return b;
}

/* ==================== INDULÓ KÉPERNYŐ ==================== */
static void build_splash(void)
{
    scr_splash = mk_screen();
    lv_obj_t *img = lv_image_create(scr_splash);
    lv_image_set_src(img, &img_logo);
    lv_obj_align(img, LV_ALIGN_TOP_MID, 0, 44);
    lv_obj_t *t = mk_label(scr_splash, f26, C_WHITE, "moOde távvezérlő");
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 262);
    sp_status = mk_label(scr_splash, f15, C_DIM, "Indulás…");
    lv_obj_align(sp_status, LV_ALIGN_TOP_MID, 0, 318);
    sp_sub = mk_label(scr_splash, f13, 0x777B82, "");
    lv_obj_align(sp_sub, LV_ALIGN_TOP_MID, 0, 348);
    lv_obj_t *v = mk_label(scr_splash, f13, 0x6A6E75, "v" APP_VERSION " · ESP-Mosaico");
    lv_obj_align(v, LV_ALIGN_BOTTOM_MID, 0, -24);
}

/* ==================== LEJÁTSZÓ ==================== */
static void show_overlay(bool on)
{
    if (on == s_overlay_on) {
        return;
    }
    s_overlay_on = on;
    if (on) {
        lv_obj_remove_flag(ov_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(btn_play, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_opa(cover, LV_OPA_30, 0);
    } else {
        lv_obj_add_flag(ov_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(btn_play, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_opa(cover, LV_OPA_COVER, 0);
    }
}

static void toggle_play(void)
{
    haptic(15);
    if (strcmp(S.state, "play") == 0) {
        moode_cmd("pause");
        strcpy(S.state, "pause");
    } else {
        moode_cmd("play");
        strcpy(S.state, "play");
    }
    lv_label_set_text(lbl_play, strcmp(S.state, "play") == 0 ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
}

static void play_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_SHORT_CLICKED) {
        toggle_play();
    } else if (c == LV_EVENT_LONG_PRESSED) {
        haptic(70);
        moode_cmd("stop");
        strcpy(S.state, "stop");
        S.elapsed = 0;
        lv_label_set_text(lbl_play, LV_SYMBOL_PLAY);
        lv_obj_remove_flag(toast, LV_OBJ_FLAG_HIDDEN);
        s_drag_end_tick = lv_tick_get();
    }
}

static void mute_cb(lv_event_t *e)
{
    haptic(15);
    moode_cmd("set_volume -mute");
    S.mute = !S.mute;
}
static void prev_cb(lv_event_t *e)
{
    haptic(15);
    if (!S.is_radio && S.elapsed > 3) {
        moode_cmd("seekcur 0");
    } else {
        moode_cmd("previous");
    }
}
static void next_cb(lv_event_t *e)
{
    haptic(15);
    moode_cmd("next");
}
static void gear_cb(lv_event_t *e);
static void show_list(void);

/* a hangerőgyűrű alsó rése (hangerő és idő felirata): koppintásra a lista nyílik */
static bool in_list_zone(int dx, int dy, int r)
{
    return r >= R_SEEK_MAX - 10 && dy > 0 && abs(dx) < dy;
}

static void update_drag(int dx, int dy)
{
    char buf[24];
    if (s_drag == DRAG_SEEK) {
        float a = atan2f((float)dx, (float)-dy);
        if (a < 0) {
            a += 2 * (float)M_PI;
        }
        s_drag_val = (int)(S.duration * a / (2 * (float)M_PI));
        lv_arc_set_value(arc_pos, S.duration ? s_drag_val * 1000 / S.duration : 0);
        fmt_time(s_drag_val, buf, sizeof(buf));
        lv_label_set_text(ov_val, buf);
        char t[40], d[12];
        fmt_time(S.duration, d, sizeof(d));
        snprintf(t, sizeof(t), "/ %s", d);
        lv_label_set_text(ov_sub, t);
    } else if (s_drag == DRAG_VOL) {
        float th = atan2f((float)dy, (float)dx) * 180.0f / (float)M_PI;
        float rel = fmodf(th - 135.0f + 720.0f, 360.0f);
        if (rel > 270.0f) {
            rel = rel > 315.0f ? 0.0f : 270.0f;
        }
        int v = (int)lroundf(rel / 270.0f * 100.0f);
        if (v / 5 != s_drag_val / 5) {
            haptic(10);                     /* 5 %-onként kattanás */
        }
        s_drag_val = v;
        lv_arc_set_value(arc_vol, v);
        snprintf(buf, sizeof(buf), "%d", v);
        lv_label_set_text(ov_val, buf);
        snprintf(buf, sizeof(buf), LV_SYMBOL_VOLUME_MAX " %d", v);
        lv_label_set_text(lbl_vol, buf);
        if (v != s_vol_sent && lv_tick_elaps(s_vol_send_tick) > 150) {
            moode_cmd("set_volume %d", v);
            s_vol_sent = v;
            s_vol_send_tick = lv_tick_get();
        }
    }
}

static void touch_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c != LV_EVENT_PRESSED && c != LV_EVENT_PRESSING && c != LV_EVENT_RELEASED) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    int dx = p.x - CX, dy = p.y - CY;
    int r = (int)sqrtf((float)(dx * dx + dy * dy));

    if (c == LV_EVENT_PRESSED) {
        if (in_list_zone(dx, dy, r)) {
            s_drag = DRAG_LIST;
        } else if (r < R_COVER) {
            s_drag = DRAG_PLAY;
        } else if (r < R_SEEK_MAX) {
            s_drag = (S.duration > 0 && !S.is_radio) ? DRAG_SEEK : DRAG_NONE;
        } else {
            s_drag = S.reachable ? DRAG_VOL : DRAG_NONE;
        }
        if (s_drag == DRAG_SEEK || s_drag == DRAG_VOL) {
            lv_label_set_text(ov_cap, s_drag == DRAG_SEEK ? "UGRÁS IDE" : "HANGERŐ");
            lv_obj_set_style_text_color(ov_cap, lv_color_hex(s_drag == DRAG_SEEK ? C_AMBER : C_WHITE), 0);
            lv_label_set_text(ov_sub, s_drag == DRAG_VOL ? "a 100-ból" : "");
            s_drag_val = s_drag == DRAG_VOL ? S.volume : S.elapsed;
            show_overlay(true);
            haptic(10);
            update_drag(dx, dy);
        }
    } else if (c == LV_EVENT_PRESSING) {
        if (s_drag == DRAG_SEEK || s_drag == DRAG_VOL) {
            update_drag(dx, dy);
        }
    } else if (c == LV_EVENT_RELEASED) {
        if (s_drag == DRAG_LIST) {
            if (in_list_zone(dx, dy, r)) {
                haptic(10);
                s_drag = DRAG_NONE;
                show_list();
                return;
            }
        } else if (s_drag == DRAG_PLAY) {
            toggle_play();
        } else if (s_drag == DRAG_SEEK) {
            moode_cmd("seekcur %d", s_drag_val);
            S.elapsed = s_drag_val;
            s_state_tick = lv_tick_get();
            haptic(20);
        } else if (s_drag == DRAG_VOL) {
            if (s_drag_val != s_vol_sent) {
                moode_cmd("set_volume %d", s_drag_val);
            }
            S.volume = s_drag_val;
            S.mute = false;
            s_vol_sent = -1;
        }
        s_drag_end_tick = lv_tick_get();
        s_drag = DRAG_NONE;
    }
}

static lv_obj_t *mk_arc(lv_obj_t *p, int size, int w, int rot, int bg_end, int range, uint32_t color)
{
    lv_obj_t *a = lv_arc_create(p);
    lv_obj_set_size(a, size, size);
    lv_obj_center(a);
    lv_arc_set_rotation(a, rot);
    lv_arc_set_bg_angles(a, 0, bg_end);
    lv_arc_set_range(a, 0, range);
    lv_arc_set_value(a, 0);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a, w, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(a, 40, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, w, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(color), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(a, lv_color_hex(color), LV_PART_KNOB);
    lv_obj_set_style_pad_all(a, 3, LV_PART_KNOB);
    lv_obj_set_style_border_color(a, lv_color_hex(C_BG), LV_PART_KNOB);
    lv_obj_set_style_border_width(a, 3, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(a, 0, LV_PART_KNOB);
    return a;
}

static void build_main(void)
{
    scr_main = mk_screen();

    /* elmosott borító a háttérben */
    img_bg = lv_image_create(scr_main);
    lv_obj_set_pos(img_bg, 0, 0);
    lv_obj_set_size(img_bg, 480, 480);
    lv_obj_remove_flag(img_bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(img_bg, LV_OBJ_FLAG_HIDDEN);

    /* gyűrűk: belső = pozíció (teljes kör), külső = hangerő (270°, alul rés) */
    arc_pos = mk_arc(scr_main, 264, 8, 270, 360, 1000, C_AMBER);
    arc_vol = mk_arc(scr_main, 342, 10, 135, 270, 100, C_WHITE);

    /* borító helye (a valódi borító a következő verzióban jön) */
    cover = lv_obj_create(scr_main);
    lv_obj_set_size(cover, R_COVER * 2, R_COVER * 2);
    lv_obj_center(cover);
    lv_obj_set_style_radius(cover, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(cover, lv_color_hex(0x1B2547), 0);
    lv_obj_set_style_border_width(cover, 0, 0);
    lv_obj_set_style_pad_all(cover, 0, 0);
    lv_obj_set_style_clip_corner(cover, true, 0);      /* a borító kör alakú legyen */
    lv_obj_set_style_shadow_width(cover, 30, 0);
    lv_obj_set_style_shadow_color(cover, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(cover, 150, 0);
    lv_obj_remove_flag(cover, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    img_cover = lv_image_create(cover);
    lv_obj_center(img_cover);
    lv_obj_remove_flag(img_cover, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(img_cover, LV_OBJ_FLAG_HIDDEN);
    cover_icon = mk_label(cover, &lv_font_montserrat_48, 0x3A4A7A, LV_SYMBOL_AUDIO);
    lv_obj_align(cover_icon, LV_ALIGN_CENTER, 0, -46);

    /* "ÉLŐ" jelvény rádiónál */
    lbl_live = mk_label(scr_main, f13, C_AMBER, "• ÉLŐ");
    lv_obj_align(lbl_live, LV_ALIGN_TOP_MID, 0, 104);
    lv_obj_add_flag(lbl_live, LV_OBJ_FLAG_HIDDEN);

    /* érintési réteg: a lenyomás helye dönti el a módot */
    lv_obj_t *touch = lv_obj_create(scr_main);
    lv_obj_remove_style_all(touch);
    lv_obj_set_size(touch, 480, 480);
    lv_obj_add_flag(touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(touch, touch_cb, LV_EVENT_ALL, NULL);

    /* lejátszás / szünet (hosszan: stop) */
    btn_play = lv_button_create(scr_main);
    lv_obj_set_size(btn_play, 88, 88);
    lv_obj_center(btn_play);
    lv_obj_set_style_radius(btn_play, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn_play, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(btn_play, 150, 0);
    lv_obj_set_style_bg_color(btn_play, lv_color_hex(0x333333), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(btn_play, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(btn_play, 64, 0);
    lv_obj_set_style_border_width(btn_play, 1, 0);
    lv_obj_set_style_shadow_width(btn_play, 0, 0);
    lbl_play = mk_label(btn_play, &lv_font_montserrat_28, C_WHITE, LV_SYMBOL_PLAY);
    lv_obj_center(lbl_play);
    lv_obj_add_event_cb(btn_play, play_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(btn_play, play_cb, LV_EVENT_LONG_PRESSED, NULL);

    /* húzás közbeni középső kijelzés */
    ov_box = lv_obj_create(scr_main);
    lv_obj_remove_style_all(ov_box);
    lv_obj_set_size(ov_box, 200, 200);
    lv_obj_center(ov_box);
    lv_obj_remove_flag(ov_box, LV_OBJ_FLAG_CLICKABLE);
    ov_cap = mk_label(ov_box, f13, C_WHITE, "");
    lv_obj_align(ov_cap, LV_ALIGN_CENTER, 0, -52);
    ov_val = mk_label(ov_box, f60, C_WHITE, "");
    lv_obj_align(ov_val, LV_ALIGN_CENTER, 0, 0);
    ov_sub = mk_label(ov_box, f15, C_DIM, "");
    lv_obj_align(ov_sub, LV_ALIGN_CENTER, 0, 50);
    lv_obj_add_flag(ov_box, LV_OBJ_FLAG_HIDDEN);

    /* "Leállítva" jelzés */
    toast = mk_label(scr_main, f13, C_WHITE, LV_SYMBOL_STOP "  Leállítva");
    lv_obj_set_style_bg_color(toast, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(toast, 200, 0);
    lv_obj_set_style_pad_hor(toast, 14, 0);
    lv_obj_set_style_pad_ver(toast, 6, 0);
    lv_obj_set_style_radius(toast, 15, 0);
    lv_obj_align(toast, LV_ALIGN_CENTER, 0, 72);
    lv_obj_add_flag(toast, LV_OBJ_FLAG_HIDDEN);

    /* cím, előadó */
    lbl_title = mk_label(scr_main, f20, C_WHITE, "Csatlakozás…");
    lv_obj_set_width(lbl_title, 288);
    lv_obj_set_style_text_align(lbl_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(lbl_title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_align(lbl_title, LV_ALIGN_TOP_MID, 0, 18);
    lbl_artist = mk_label(scr_main, f15, C_DIM, "");
    lv_obj_set_width(lbl_artist, 288);
    lv_obj_set_style_text_align(lbl_artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(lbl_artist, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_align(lbl_artist, LV_ALIGN_TOP_MID, 0, 46);

    /* hangerő a gyűrű résében, alatta idő */
    lbl_vol = mk_label(scr_main, f15, C_WHITE, "");
    lv_obj_align(lbl_vol, LV_ALIGN_TOP_MID, 0, 388);
    lbl_time = mk_label(scr_main, f15, C_DIM, "");
    lv_obj_align(lbl_time, LV_ALIGN_TOP_MID, 0, 434);
    lv_obj_t *li = mk_label(scr_main, &lv_font_montserrat_16, C_DIM, LV_SYMBOL_LIST);
    lv_obj_align(li, LV_ALIGN_TOP_MID, 0, 456);     /* a résre koppintva: lista */

    /* sarokgombok */
    btn_mute = round_btn(scr_main, 12, 12, 72, LV_SYMBOL_MUTE, mute_cb, NULL);
    round_btn(scr_main, 396, 12, 72, LV_SYMBOL_SETTINGS, gear_cb, NULL);
    round_btn(scr_main, 12, 396, 72, LV_SYMBOL_PREV, prev_cb, NULL);
    round_btn(scr_main, 396, 396, 72, LV_SYMBOL_NEXT, next_cb, NULL);
}

static void refresh_main(void)
{
    char buf[320];
    if (!S.reachable) {
        lv_label_set_text(lbl_title, "A moOde nem érhető el");
        snprintf(buf, sizeof(buf), "%s · Beállítások → moOde", g_cfg.host);
        lv_label_set_text(lbl_artist, buf);
        lv_label_set_text(lbl_vol, "");
        lv_label_set_text(lbl_time, "");
        return;
    }
    if (S.is_radio) {
        lv_label_set_text(lbl_title, S.album[0] ? S.album : "Webrádió");
        lv_label_set_text(lbl_artist, S.title);
    } else {
        lv_label_set_text(lbl_title, S.title[0] ? S.title : (S.file[0] ? S.file : "Nincs lejátszás"));
        if (S.album[0]) {
            snprintf(buf, sizeof(buf), "%s · %s", S.artist, S.album);
        } else {
            strlcpy(buf, S.artist, sizeof(buf));
        }
        lv_label_set_text(lbl_artist, buf);
    }

    if (s_drag != DRAG_VOL) {
        lv_arc_set_value(arc_vol, S.volume);
        uint32_t vc = S.mute ? C_MUTED : C_WHITE;
        lv_obj_set_style_arc_color(arc_vol, lv_color_hex(vc), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(arc_vol, lv_color_hex(vc), LV_PART_KNOB);
        if (S.mute) {
            lv_label_set_text(lbl_vol, LV_SYMBOL_MUTE " Némítva");
        } else {
            snprintf(buf, sizeof(buf), LV_SYMBOL_VOLUME_MAX " %d", S.volume);
            lv_label_set_text(lbl_vol, buf);
        }
        lv_obj_set_style_text_color(lbl_vol, lv_color_hex(vc), 0);
        lv_obj_set_style_bg_opa(btn_mute, S.mute ? 90 : 20, 0);
        lv_obj_set_style_bg_color(btn_mute, lv_color_hex(S.mute ? C_AMBER : 0xFFFFFF), 0);
    }

    lv_label_set_text(lbl_play, strcmp(S.state, "play") == 0 ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);

    if (S.is_radio) {
        lv_obj_remove_flag(lbl_live, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_arc_color(arc_pos, lv_color_hex(C_AMBER), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(arc_pos, 90, LV_PART_MAIN);
        lv_obj_set_style_opa(arc_pos, LV_OPA_TRANSP, LV_PART_INDICATOR);
        lv_obj_set_style_opa(arc_pos, LV_OPA_TRANSP, LV_PART_KNOB);
        snprintf(buf, sizeof(buf), "%s · %s", S.encoded, S.bitrate);
        lv_label_set_text(lbl_time, buf);
    } else {
        lv_obj_add_flag(lbl_live, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_arc_color(arc_pos, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(arc_pos, 40, LV_PART_MAIN);
        lv_obj_set_style_opa(arc_pos, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_opa(arc_pos, LV_OPA_COVER, LV_PART_KNOB);
    }
}

/* idő léptetése két lekérdezés között */
static void tick_main(void)
{
    if (!S.reachable || S.is_radio || s_drag == DRAG_SEEK) {
        return;
    }
    int el = S.elapsed;
    if (strcmp(S.state, "play") == 0) {
        el += lv_tick_elaps(s_state_tick) / 1000;
    }
    if (S.duration > 0 && el > S.duration) {
        el = S.duration;
    }
    lv_arc_set_value(arc_pos, S.duration > 0 ? el * 1000 / S.duration : 0);
    char a[12], d[12], buf[32];
    fmt_time(el, a, sizeof(a));
    fmt_time(S.duration, d, sizeof(d));
    snprintf(buf, sizeof(buf), "%s / %s", a, d);
    lv_label_set_text(lbl_time, buf);
}

/* ==================== LISTA: SOR / RÁDIÓ / MENTETT LISTÁK ==================== */
static const char *TAB_SHORT[3] = { "Sor", "Rádió", "Listák" };
static const char *TAB_TITLE[3] = { "Lejátszási sor", "Rádióállomások", "Mentett listák" };
static const char *TAB_HINT[3] = {
    "Koppints egy számra: onnan folytatódik",
    "Koppintás: a mostani szám után · hosszan: azonnal",
    "Koppintás: a mostani szám után · hosszan: csak ez szól",
};

static void row_mark(lv_obj_t *b, bool cur)
{
    lv_obj_set_style_bg_color(b, lv_color_hex(cur ? 0x2A2112 : C_ROW), 0);
    lv_obj_set_style_border_width(b, cur ? 1 : 0, 0);
}

static void row_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= s_lv.count) {
        return;
    }
    bool hold = lv_event_get_code(e) == LV_EVENT_LONG_PRESSED;
    const list_item_t *it = &s_lv.items[i];
    char buf[120];
    haptic(hold ? 40 : 15);
    switch (s_tab) {
    case LIST_QUEUE:
        moode_cmd("play %d", it->pos);
        moode_list_watch(false, LIST_QUEUE);
        go_screen(scr_main);
        break;
    case LIST_RADIO:
        settings_recent_push(it->name);
        moode_list_action(hold ? ACT_RADIO_NOW : ACT_RADIO_NEXT, it->name);
        if (hold) {
            moode_list_watch(false, LIST_RADIO);
            go_screen(scr_main);
        } else {
            snprintf(buf, sizeof(buf), LV_SYMBOL_OK " A mostani szám után: %s", it->name);
            lv_label_set_text(ls_info, buf);
        }
        break;
    case LIST_PLAYLISTS:
        moode_list_action(hold ? ACT_PL_NOW : ACT_PL_NEXT, it->name);
        if (hold) {
            moode_list_watch(false, LIST_PLAYLISTS);
            go_screen(scr_main);
        } else {
            snprintf(buf, sizeof(buf), LV_SYMBOL_OK " A mostani szám után: %s", it->name);
            lv_label_set_text(ls_info, buf);
        }
        break;
    }
}

static lv_obj_t *add_row(int idx, bool recent)
{
    const list_item_t *it = &s_lv.items[idx];
    bool queue = s_tab == LIST_QUEUE;
    const char *sub = recent ? "Legutóbb hallgatott" : it->sub;
    lv_obj_t *b = lv_button_create(ls_list);
    lv_obj_set_size(b, 400, sub[0] ? 64 : 52);
    lv_obj_set_style_radius(b, 18, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x2A2C31), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, lv_color_hex(C_AMBER), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, 16, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    row_mark(b, false);
    int x = 0;
    if (queue) {                                /* sorszám, 1-től */
        char n[12];
        snprintf(n, sizeof(n), "%d", it->pos + 1);
        lv_obj_t *nl = mk_label(b, f13, C_DIM, n);
        lv_obj_set_width(nl, 40);
        lv_obj_align(nl, LV_ALIGN_LEFT_MID, 0, 0);
        x = 44;
    } else if (s_tab == LIST_PLAYLISTS) {
        const char *ic = strcmp(it->name, "Favorites") == 0 ? LV_SYMBOL_OK : LV_SYMBOL_LIST;
        lv_obj_t *il = mk_label(b, &lv_font_montserrat_16, C_DIM, ic);
        lv_obj_align(il, LV_ALIGN_LEFT_MID, 0, 0);
        x = 30;
    }
    lv_obj_t *nm = mk_label(b, f20, C_WHITE, it->name);
    lv_obj_set_width(nm, 360 - x);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
    lv_obj_align(nm, LV_ALIGN_LEFT_MID, x, sub[0] ? -11 : 0);
    if (sub[0]) {
        lv_obj_t *sl = mk_label(b, f13, recent ? C_AMBER : C_DIM, sub);
        lv_obj_set_width(sl, 360 - x);
        lv_label_set_long_mode(sl, LV_LABEL_LONG_DOT);
        lv_obj_align(sl, LV_ALIGN_LEFT_MID, x, 14);
    }
    lv_obj_add_event_cb(b, row_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)idx);
    if (!queue) {
        lv_obj_add_event_cb(b, row_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)idx);
    }
    return b;
}

/* a sorokat adagokban építjük fel, hogy az első elemek rögtön látsszanak */
#define FILL_BATCH 8
static lv_timer_t *s_fill_timer;
static int s_fill_i;

static void fill_stop(void)
{
    if (s_fill_timer) {
        lv_timer_pause(s_fill_timer);
    }
}

static void fill_step(lv_timer_t *t)
{
    if (lv_screen_active() != scr_list) {
        fill_stop();
        return;
    }
    for (int n = 0; n < FILL_BATCH && s_fill_i < s_lv.count; n++, s_fill_i++) {
        int i = s_fill_i;
        lv_obj_t *b = add_row(i, false);
        if (s_tab == LIST_QUEUE) {
            s_qrows[i] = b;
            if (s_lv.items[i].pos == s_lv.cur) {
                row_mark(b, true);
                lv_obj_update_layout(ls_list);
                lv_obj_scroll_to_view(b, LV_ANIM_OFF);
            }
        }
    }
    if (s_fill_i >= s_lv.count) {
        fill_stop();
    }
}

static void fill_list(void)
{
    char buf[120];
    fill_stop();
    lv_obj_clean(ls_list);
    memset(s_qrows, 0, sizeof(s_qrows));
    if (!s_lv.ok) {
        lv_label_set_text(ls_info, "A lista nem tölthető be.");
        return;
    }
    if (s_lv.count == 0) {
        lv_label_set_text(ls_info, s_tab == LIST_QUEUE ? "A sor üres." :
                          s_tab == LIST_RADIO ? "Nincs rádióállomás." : "Nincs mentett lista.");
        return;
    }
    if (s_tab == LIST_RADIO) {                  /* legutóbbiak elöl */
        for (int r = 0; r < 5; r++) {
            for (int i = 0; g_cfg.recent[r][0] && i < s_lv.count; i++) {
                if (strcmp(s_lv.items[i].name, g_cfg.recent[r]) == 0) {
                    add_row(i, true);
                    break;
                }
            }
        }
    }
    if (s_tab == LIST_QUEUE && s_lv.total > s_lv.count) {
        snprintf(buf, sizeof(buf), "%d elem a(z) %d közül, az aktuális körül", s_lv.count, s_lv.total);
        lv_label_set_text(ls_info, buf);
    } else {
        lv_label_set_text(ls_info, TAB_HINT[s_tab]);
    }
    s_fill_i = 0;
    if (!s_fill_timer) {
        s_fill_timer = lv_timer_create(fill_step, 30, NULL);
    }
    fill_step(s_fill_timer);            /* az első adag azonnal */
    if (s_fill_i < s_lv.count) {
        lv_timer_resume(s_fill_timer);
    }
}

/* a sorban továbblépett: csak a kiemelést tesszük át */
static void queue_cur_changed(int cur)
{
    for (int i = 0; i < s_lv.count; i++) {
        if (s_qrows[i] && (s_lv.items[i].pos == s_lv.cur || s_lv.items[i].pos == cur)) {
            row_mark(s_qrows[i], s_lv.items[i].pos == cur);
        }
    }
    s_lv.cur = cur;
}

static void set_tab(list_kind_t t)
{
    s_tab = t;
    for (int i = 0; i < 3; i++) {
        bool on = i == (int)t;
        lv_obj_set_style_bg_color(ls_tabs[i], lv_color_hex(on ? C_AMBER : C_ROW), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(ls_tabs[i], 0), lv_color_hex(on ? 0x000000 : C_WHITE), 0);
    }
    lv_label_set_text(ls_title, TAB_TITLE[t]);
    fill_stop();
    lv_obj_clean(ls_list);
    memset(s_qrows, 0, sizeof(s_qrows));
    s_lv.count = 0;
    lv_label_set_text(ls_info, "Betöltés…");
    moode_list_watch(true, t);
    moode_list_request(t);
}

static void tab_cb(lv_event_t *e)
{
    list_kind_t t = (list_kind_t)(intptr_t)lv_event_get_user_data(e);
    if (t != s_tab) {
        haptic(10);
        set_tab(t);
    }
}

static void list_back_cb(lv_event_t *e)
{
    moode_list_watch(false, s_tab);
    go_screen(scr_main);
}

static void build_list(void)
{
    scr_list = mk_screen();
    ls_title = header(scr_list, "", list_back_cb);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = lv_button_create(scr_list);
        lv_obj_set_size(b, 124, 44);
        lv_obj_set_pos(b, 46 + i * 132, 98);
        lv_obj_set_style_radius(b, 22, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_t *l = mk_label(b, f15, C_WHITE, TAB_SHORT[i]);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, tab_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        ls_tabs[i] = b;
    }
    ls_list = lv_obj_create(scr_list);
    lv_obj_remove_style_all(ls_list);
    lv_obj_set_size(ls_list, 400, 246);
    lv_obj_set_pos(ls_list, 40, 154);
    lv_obj_set_flex_flow(ls_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(ls_list, 8, 0);
    lv_obj_set_scroll_dir(ls_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(ls_list, LV_SCROLLBAR_MODE_OFF);
    ls_info = mk_label(scr_list, f13, C_DIM, "");
    lv_obj_set_width(ls_info, 320);
    lv_obj_set_style_text_align(ls_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(ls_info, LV_LABEL_LONG_WRAP);
    lv_obj_align(ls_info, LV_ALIGN_TOP_MID, 0, 412);
}

static void show_list(void)
{
    go_screen(scr_list);
    set_tab(s_tab);
}

/* ==================== BEÁLLÍTÁSOK ==================== */
static void show_settings(void);
static void show_wifi_list(void);
static void show_moode(void);

static void back_to_main_cb(lv_event_t *e)
{
    go_screen(scr_main);
}
static void gear_cb(lv_event_t *e)
{
    haptic(10);
    show_settings();
}
static void set_wifi_cb(lv_event_t *e)
{
    show_wifi_list();
}
static void set_moode_cb(lv_event_t *e)
{
    show_moode();
}
static const scr_preset_t *cur_preset(void)
{
    return &SCR_PRESETS[g_cfg.scr < SCR_PRESET_COUNT ? g_cfg.scr : 1];
}
static void set_scr_cb(lv_event_t *e)
{
    haptic(10);
    g_cfg.scr = (g_cfg.scr + 1) % SCR_PRESET_COUNT;     /* koppintásra a következő beállítás */
    settings_save();
    lv_label_set_text(set_scr_sub, cur_preset()->label);
}

static void build_settings(void)
{
    scr_settings = mk_screen();
    header(scr_settings, "Beállítások", back_to_main_cb);
    row_btn(scr_settings, 112, 76, LV_SYMBOL_WIFI "  Wi-Fi", &set_wifi_sub, set_wifi_cb);
    row_btn(scr_settings, 196, 76, LV_SYMBOL_AUDIO "  moOde lejátszó", &set_moode_sub, set_moode_cb);
    row_btn(scr_settings, 280, 76, LV_SYMBOL_EYE_OPEN "  Kijelző", &set_scr_sub, set_scr_cb);

    lv_obj_t *img = lv_image_create(scr_settings);
    lv_image_set_src(img, &img_logo);
    lv_image_set_scale(img, 74);     /* ~29%: kb. 27×56 px */
    lv_obj_align(img, LV_ALIGN_BOTTOM_MID, -110, -18);
    set_footer = mk_label(scr_settings, f13, C_DIM, "");
    lv_obj_align(set_footer, LV_ALIGN_BOTTOM_MID, 14, -28);
}

static const char *wifi_state_text(wifi_st_t st)
{
    switch (st) {
    case WIFI_ST_CONNECTED:  return "csatlakozva";
    case WIFI_ST_CONNECTING: return "csatlakozás…";
    case WIFI_ST_FAILED:     return "nem érhető el";
    default:                 return "nincs beállítva";
    }
}

static void show_settings(void)
{
    char buf[160];
    snprintf(buf, sizeof(buf), "%s · %s", g_cfg.ssid[0] ? g_cfg.ssid : "—",
             wifi_state_text(wifi_mgr_state()));
    lv_label_set_text(set_wifi_sub, buf);
    const char *ip = moode_ip();
    snprintf(buf, sizeof(buf), "%s%s%s", g_cfg.host, ip[0] ? " · " : "", ip);
    lv_label_set_text(set_moode_sub, buf);
    int rssi = wifi_mgr_rssi();
    if (rssi) {
        snprintf(buf, sizeof(buf), "moOde távvezérlő v%s\nJel: %d dBm", APP_VERSION, rssi);
    } else {
        snprintf(buf, sizeof(buf), "moOde távvezérlő v%s", APP_VERSION);
    }
    lv_label_set_text(set_footer, buf);
    lv_label_set_text(set_scr_sub, cur_preset()->label);
    go_screen(scr_settings);
}

/* ==================== BILLENTYŰZET ==================== */
static void kb_back_cb(lv_event_t *e)
{
    go_screen(s_kb_back_to);
}
static void kb_eye_cb(lv_event_t *e)
{
    bool pw = !lv_textarea_get_password_mode(kb_ta);
    lv_textarea_set_password_mode(kb_ta, pw);
    lv_label_set_text(kb_eye_lbl, pw ? LV_SYMBOL_EYE_CLOSE : LV_SYMBOL_EYE_OPEN);
}
static void kb_event_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_READY) {
        if (s_kb_done) {
            s_kb_done(lv_textarea_get_text(kb_ta));
        }
    } else if (c == LV_EVENT_CANCEL) {
        go_screen(s_kb_back_to);
    }
}

static void build_keyboard(void)
{
    scr_kb = mk_screen();
    round_btn(scr_kb, 12, 12, 72, LV_SYMBOL_LEFT, kb_back_cb, NULL);
    kb_cap = mk_label(scr_kb, f13, C_DIM, "");
    lv_obj_align(kb_cap, LV_ALIGN_TOP_MID, 0, 24);
    kb_name = mk_label(scr_kb, f20, C_WHITE, "");
    lv_obj_set_width(kb_name, 288);
    lv_obj_set_style_text_align(kb_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(kb_name, LV_LABEL_LONG_DOT);
    lv_obj_align(kb_name, LV_ALIGN_TOP_MID, 0, 44);

    kb_ta = lv_textarea_create(scr_kb);
    lv_textarea_set_one_line(kb_ta, true);
    lv_obj_set_size(kb_ta, 432, 56);
    lv_obj_set_pos(kb_ta, 24, 100);
    lv_obj_set_style_text_font(kb_ta, f22, 0);
    lv_obj_set_style_text_color(kb_ta, lv_color_hex(C_WHITE), 0);
    lv_obj_set_style_bg_color(kb_ta, lv_color_hex(C_ROW), 0);
    lv_obj_set_style_border_color(kb_ta, lv_color_hex(C_AMBER), 0);
    lv_obj_set_style_border_width(kb_ta, 1, 0);
    lv_obj_set_style_radius(kb_ta, 16, 0);
    lv_obj_set_style_pad_right(kb_ta, 56, 0);

    lv_obj_t *eye = lv_button_create(scr_kb);
    lv_obj_set_size(eye, 48, 48);
    lv_obj_set_pos(eye, 404, 104);
    lv_obj_set_style_bg_opa(eye, LV_OPA_TRANSP, 0);
    lv_obj_set_style_shadow_width(eye, 0, 0);
    kb_eye_lbl = mk_label(eye, &lv_font_montserrat_20, C_DIM, LV_SYMBOL_EYE_CLOSE);
    lv_obj_center(kb_eye_lbl);
    lv_obj_add_event_cb(eye, kb_eye_cb, LV_EVENT_CLICKED, NULL);

    kb_kb = lv_keyboard_create(scr_kb);
    lv_obj_set_size(kb_kb, 470, 300);
    lv_obj_align(kb_kb, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_keyboard_set_textarea(kb_kb, kb_ta);
    lv_obj_set_style_bg_color(kb_kb, lv_color_hex(C_BG), 0);
    lv_obj_set_style_border_width(kb_kb, 0, 0);
    lv_obj_set_style_pad_all(kb_kb, 2, 0);
    lv_obj_set_style_pad_gap(kb_kb, 6, 0);
    lv_obj_set_style_bg_color(kb_kb, lv_color_hex(C_KEY), LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb_kb, lv_color_hex(C_WHITE), LV_PART_ITEMS);
    lv_obj_set_style_text_font(kb_kb, f20, LV_PART_ITEMS);
    lv_obj_set_style_radius(kb_kb, 10, LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb_kb, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(kb_kb, 0, LV_PART_ITEMS);
    lv_obj_add_event_cb(kb_kb, kb_event_cb, LV_EVENT_ALL, NULL);
}

static void show_keyboard(const char *caption, const char *name, const char *initial,
                          bool password, kb_done_cb_t done, lv_obj_t *back_to)
{
    lv_label_set_text(kb_cap, caption);
    lv_label_set_text(kb_name, name);
    lv_textarea_set_text(kb_ta, initial ? initial : "");
    lv_textarea_set_password_mode(kb_ta, password);
    lv_label_set_text(kb_eye_lbl, password ? LV_SYMBOL_EYE_CLOSE : LV_SYMBOL_EYE_OPEN);
    lv_keyboard_set_mode(kb_kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    s_kb_done = done;
    s_kb_back_to = back_to;
    go_screen(scr_kb);
}

/* ==================== WI-FI LISTA ==================== */
#define MAX_NETS 20
static wifi_net_t s_nets[MAX_NETS];
static volatile int s_net_count;
static volatile bool s_scan_busy, s_scan_done;

static void show_connecting(const char *ssid)
{
    lv_label_set_text(sp_status, "Csatlakozás…");
    lv_label_set_text(sp_sub, ssid);
    go_screen(scr_splash);
}

static void wifi_pw_done(const char *pw)
{
    wifi_mgr_connect(s_kb_ssid, pw);
    s_auto_wifi_shown = false;
    show_connecting(s_kb_ssid);
}

static void net_click_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= s_net_count) {
        return;
    }
    strlcpy(s_kb_ssid, s_nets[i].ssid, sizeof(s_kb_ssid));
    if (s_nets[i].secure) {
        const char *init = strcmp(s_kb_ssid, g_cfg.ssid) == 0 ? g_cfg.pass : "";
        show_keyboard("Jelszó ehhez:", s_kb_ssid, init, true, wifi_pw_done, scr_wifi);
    } else {
        wifi_pw_done("");
    }
}

static void scan_task(void *arg)
{
    s_net_count = wifi_mgr_scan(s_nets, MAX_NETS);
    s_scan_done = true;
    s_scan_busy = false;
    vTaskDelete(NULL);
}

static void start_scan(void)
{
    if (s_scan_busy) {
        return;
    }
    s_scan_busy = true;
    s_scan_done = false;
    lv_obj_clean(wifi_list);
    lv_label_set_text(wifi_info, "Hálózatok keresése…");
    xTaskCreate(scan_task, "wifi_scan", 4096, NULL, 3, NULL);
}

static void refresh_cb(lv_event_t *e)
{
    haptic(10);
    start_scan();
}

static void wifi_back_cb(lv_event_t *e)
{
    if (wifi_mgr_state() == WIFI_ST_CONNECTED || g_cfg.ssid[0]) {
        show_settings();
    } else {
        go_screen(scr_splash);
    }
}

static void fill_wifi_list(void)
{
    lv_obj_clean(wifi_list);
    if (s_net_count == 0) {
        lv_label_set_text(wifi_info, "Nem találtam hálózatot. Próbáld újra.");
        return;
    }
    lv_label_set_text(wifi_info, "Csak 2,4 GHz-es hálózatok látszanak.");
    for (int i = 0; i < s_net_count; i++) {
        bool cur = wifi_mgr_state() == WIFI_ST_CONNECTED && strcmp(s_nets[i].ssid, g_cfg.ssid) == 0;
        lv_obj_t *b = lv_button_create(wifi_list);
        lv_obj_set_size(b, 416, 64);
        lv_obj_set_style_radius(b, 20, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(cur ? 0x2A2112 : C_ROW), 0);
        lv_obj_set_style_border_color(b, lv_color_hex(C_AMBER), 0);
        lv_obj_set_style_border_width(b, cur ? 1 : 0, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_pad_hor(b, 18, 0);
        int rssi = s_nets[i].rssi;
        uint32_t sc = rssi > -60 ? C_WHITE : (rssi > -72 ? C_DIM : 0x5A5E65);
        lv_obj_t *ic = mk_label(b, &lv_font_montserrat_20, sc, LV_SYMBOL_WIFI);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t *nm = mk_label(b, f20, C_WHITE, s_nets[i].ssid);
        lv_obj_set_width(nm, 290);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
        lv_obj_align(nm, LV_ALIGN_LEFT_MID, 36, cur ? -9 : 0);
        if (cur) {
            lv_obj_t *s = mk_label(b, f13, C_AMBER, "Csatlakozva");
            lv_obj_align(s, LV_ALIGN_LEFT_MID, 36, 13);
            lv_obj_t *ok = mk_label(b, &lv_font_montserrat_20, C_AMBER, LV_SYMBOL_OK);
            lv_obj_align(ok, LV_ALIGN_RIGHT_MID, 0, 0);
        } else if (!s_nets[i].secure) {
            lv_obj_t *s = mk_label(b, f13, C_DIM, "nyílt");
            lv_obj_align(s, LV_ALIGN_RIGHT_MID, 0, 0);
        }
        lv_obj_add_event_cb(b, net_click_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
}

static void build_wifi(void)
{
    scr_wifi = mk_screen();
    header(scr_wifi, "Wi-Fi", wifi_back_cb);
    round_btn(scr_wifi, 396, 12, 72, LV_SYMBOL_REFRESH, refresh_cb, NULL);
    wifi_list = lv_obj_create(scr_wifi);
    lv_obj_remove_style_all(wifi_list);
    lv_obj_set_size(wifi_list, 416, 300);
    lv_obj_set_pos(wifi_list, 32, 98);
    lv_obj_set_flex_flow(wifi_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(wifi_list, 10, 0);
    lv_obj_set_scroll_dir(wifi_list, LV_DIR_VER);
    wifi_info = mk_label(scr_wifi, f13, C_DIM, "");
    lv_obj_align(wifi_info, LV_ALIGN_BOTTOM_MID, 0, -40);
}

static void show_wifi_list(void)
{
    go_screen(scr_wifi);
    start_scan();
}

/* ==================== moOde CÍM ==================== */
static void mo_back_cb(lv_event_t *e)
{
    show_settings();
}

static void refresh_moode_screen(void)
{
    char buf[96];
    snprintf(buf, sizeof(buf), "Cím: %s", g_cfg.host);
    lv_label_set_text(mo_host, buf);
    const char *ip = moode_ip();
    snprintf(buf, sizeof(buf), "IP: %s", ip[0] ? ip : "keresés…");
    lv_label_set_text(mo_ip, buf);
}

static void set_host(const char *h)
{
    if (!h || !h[0]) {
        return;
    }
    strlcpy(g_cfg.host, h, sizeof(g_cfg.host));
    settings_save();
    moode_rehost();
    S.reachable = false;
    refresh_moode_screen();
}

static void mo_default_cb(lv_event_t *e)
{
    haptic(10);
    set_host("moode.local");
}

static void mo_manual_done(const char *t)
{
    set_host(t);
    go_screen(scr_moode);
}

static void mo_manual_cb(lv_event_t *e)
{
    show_keyboard("moOde címe (név vagy IP):", "pl. moode.local vagy 192.168.0.103",
                  g_cfg.host, false, mo_manual_done, scr_moode);
}

static void build_moode(void)
{
    scr_moode = mk_screen();
    header(scr_moode, "moOde lejátszó", mo_back_cb);
    lv_obj_t *box = lv_obj_create(scr_moode);
    lv_obj_set_size(box, 416, 92);
    lv_obj_set_pos(box, 32, 110);
    lv_obj_set_style_radius(box, 22, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x2A2112), 0);
    lv_obj_set_style_border_color(box, lv_color_hex(C_AMBER), 0);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    mo_host = mk_label(box, f20, C_WHITE, "");
    lv_obj_align(mo_host, LV_ALIGN_LEFT_MID, 4, -14);
    mo_ip = mk_label(box, f15, C_DIM, "");
    lv_obj_align(mo_ip, LV_ALIGN_LEFT_MID, 4, 16);

    row_btn(scr_moode, 220, 64, "moode.local használata", NULL, mo_default_cb);
    row_btn(scr_moode, 296, 64, "Cím megadása kézzel", NULL, mo_manual_cb);
    lv_obj_t *n = mk_label(scr_moode, f13, C_DIM,
                           "A távvezérlő a nevet jegyzi meg, nem az IP-címet,\n"
                           "így akkor is megtalálja, ha a cím megváltozik.");
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(n, LV_ALIGN_BOTTOM_MID, 0, -40);
}

static void show_moode(void)
{
    refresh_moode_screen();
    go_screen(scr_moode);
}

/* ==================== SÖTÉTÍTÉS, KIKAPCSOLÁS ==================== */
static void pwr_set(pwr_t to)
{
    if (to == s_pwr) {
        return;
    }
    pwr_t from = s_pwr;
    s_pwr = to;
    if (to == PWR_OFF) {
        lv_obj_remove_flag(s_shield, LV_OBJ_FLAG_HIDDEN);
        lv_display_enable_invalidation(NULL, false);    /* ne rajzoljon feleslegesen */
        /* Nem bsp_display_off(): az alvó kijelző nem ad TE jelet, és a rajzoló taszk
         * ráakadna, így az ébresztést sem dolgozná fel senki. 0 fényerő = fekete AMOLED. */
        bsp_display_brightness_set(0);
        moode_set_active(false);
        wifi_mgr_power_save(true);
        ESP_LOGI("pwr", "kijelző ki");
        return;
    }
    if (from == PWR_OFF) {
        lv_display_enable_invalidation(NULL, true);
        lv_obj_invalidate(lv_screen_active());
        wifi_mgr_power_save(false);
        moode_set_active(true);                         /* azonnali frissítés */
        ESP_LOGI("pwr", "kijelző be");
    }
    bsp_display_brightness_set(to == PWR_DIM ? BRIGHT_DIM : BRIGHT_ON);
}

static void shield_cb(lv_event_t *e)
{
    /* az ébresztő érintés nem jut el a gombokhoz; elengedéskor eltűnik a pajzs */
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        pwr_set(PWR_ON);
        lv_display_trigger_activity(NULL);
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        if (s_pwr != PWR_OFF) {
            lv_obj_add_flag(s_shield, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void pwr_tick(void)
{
    if (s_sleep_req) {
        s_sleep_req = false;
        pwr_set(PWR_OFF);
    }
    if (s_wake_req) {
        s_wake_req = false;
        if (s_pwr == PWR_OFF) {
            pwr_set(PWR_ON);
            lv_obj_add_flag(s_shield, LV_OBJ_FLAG_HIDDEN);
        }
        lv_display_trigger_activity(NULL);
    }
    const scr_preset_t *pr = cur_preset();
    /* húzás közben, a Wi-Fi beállítása közben és indulásnál nem kapcsolunk ki */
    lv_obj_t *cur = lv_screen_active();
    if (!pr->off_ms || s_drag != DRAG_NONE || cur == scr_kb || cur == scr_wifi || cur == scr_splash) {
        if (s_pwr == PWR_DIM) {
            pwr_set(PWR_ON);
        }
        return;
    }
    uint32_t idle = lv_display_get_inactive_time(NULL);
    switch (s_pwr) {
    case PWR_ON:
        if (idle > pr->dim_ms) {
            pwr_set(PWR_DIM);
        }
        break;
    case PWR_DIM:
        if (idle < 300) {
            pwr_set(PWR_ON);            /* sötétítve: az érintés működik és visszaadja a fényt */
        } else if (idle > pr->off_ms) {
            pwr_set(PWR_OFF);
        }
        break;
    case PWR_OFF:
        break;                          /* ébresztés: pajzs (érintés) vagy IMU */
    }
}

/* ==================== ÁLLAPOTFRISSÍTÉS (LVGL taszk) ==================== */
static void apply_timer(lv_timer_t *t)
{
    pwr_tick();
    if (s_pwr == PWR_OFF) {
        /* kikapcsolva csak az állapotot vesszük át, rajzolni nem kell */
        if (s_pending_dirty) {
            xSemaphoreTake(s_mx, portMAX_DELAY);
            S = s_pending;
            s_pending_dirty = false;
            xSemaphoreGive(s_mx);
            s_state_tick = lv_tick_get();
            s_have_state = true;
        }
        return;
    }
    /* Wi-Fi */
    if (s_wifi_dirty) {
        s_wifi_dirty = false;
        wifi_st_t st = s_wifi_pending;
        lv_obj_t *cur = lv_screen_active();
        if (cur == scr_splash) {
            lv_label_set_text(sp_status, st == WIFI_ST_CONNECTED ? "moOde keresése…" :
                              st == WIFI_ST_FAILED ? "A Wi-Fi nem érhető el" : "Csatlakozás…");
            lv_label_set_text(sp_sub, st == WIFI_ST_CONNECTED ? g_cfg.host : g_cfg.ssid);
        }
        if (cur == scr_main && st != WIFI_ST_CONNECTED) {
            lv_label_set_text(lbl_title, st == WIFI_ST_FAILED ? "A Wi-Fi nem érhető el" : "Csatlakozás a Wi-Fi-hez…");
            lv_label_set_text(lbl_artist, g_cfg.ssid);
        }
        /* ~30 mp sikertelen próbálkozás után magától felajánljuk a hálózatlistát */
        if (st == WIFI_ST_FAILED && !s_auto_wifi_shown && (cur == scr_splash || cur == scr_main)) {
            s_auto_wifi_shown = true;
            show_wifi_list();
        }
        if (st == WIFI_ST_CONNECTED) {
            s_auto_wifi_shown = false;
        }
    }

    /* moOde */
    if (s_pending_dirty) {
        xSemaphoreTake(s_mx, portMAX_DELAY);
        moode_state_t n = s_pending;
        s_pending_dirty = false;
        xSemaphoreGive(s_mx);
        /* ha épp húzzuk a hangerőt, ne ugorjon vissza */
        if (s_drag == DRAG_VOL || lv_tick_elaps(s_drag_end_tick) < 1500) {
            n.volume = S.volume;
            n.mute = S.mute;
        }
        S = n;
        s_have_state = true;
        s_state_tick = lv_tick_get();
        if (lv_screen_active() == scr_splash && wifi_mgr_state() == WIFI_ST_CONNECTED) {
            go_screen(scr_main);
        }
        refresh_main();
        if (lv_screen_active() == scr_moode) {
            refresh_moode_screen();
        }
    }

    /* borító */
    if (s_cov_dirty) {
        xSemaphoreTake(s_mx, portMAX_DELAY);
        const lv_image_dsc_t *cv = s_cov_pending, *bg = s_bg_pending;
        s_cov_dirty = false;
        xSemaphoreGive(s_mx);
        if (cv && bg) {
            /* ugyanaz a puffer lehet új tartalommal: előbb levesszük, hogy újrarajzolja */
            lv_image_set_src(img_cover, NULL);
            lv_image_set_src(img_bg, NULL);
            lv_image_set_src(img_cover, cv);
            lv_image_set_src(img_bg, bg);
            lv_obj_remove_flag(img_cover, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(img_bg, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(cover_icon, LV_OBJ_FLAG_HIDDEN);
            lv_obj_invalidate(scr_main);
        } else {
            lv_obj_add_flag(img_cover, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(img_bg, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(cover_icon, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* lista megjött */
    if (s_list_dirty) {
        xSemaphoreTake(s_mx, portMAX_DELAY);
        bool mine = s_lp.kind == s_tab;         /* egy korábbi fül késve érkező listáját eldobjuk */
        if (mine) {
            list_copy(&s_lv, &s_lp);
        }
        s_list_dirty = false;
        xSemaphoreGive(s_mx);
        if (mine && lv_screen_active() == scr_list) {
            fill_list();
        }
    }
    if (s_qcur_dirty) {
        s_qcur_dirty = false;
        if (s_tab == LIST_QUEUE && lv_screen_active() == scr_list) {
            queue_cur_changed(s_qcur_pending);
        }
    }

    /* Wi-Fi keresés kész */
    if (s_scan_done) {
        s_scan_done = false;
        fill_wifi_list();
    }

    /* húzás utáni kijelzés és "Leállítva" eltüntetése */
    if (s_drag == DRAG_NONE && lv_tick_elaps(s_drag_end_tick) > 1500) {
        show_overlay(false);
        lv_obj_add_flag(toast, LV_OBJ_FLAG_HIDDEN);
    }

    if (s_have_state && lv_screen_active() == scr_main) {
        tick_main();
    }
}

static void first_screen_cb(lv_timer_t *t)
{
    if (!g_cfg.ssid[0]) {
        s_auto_wifi_shown = true;
        show_wifi_list();
    }
}

void ui_init(void)
{
    s_mx = xSemaphoreCreateMutex();
    s_lp.items = heap_caps_calloc(LIST_MAX, sizeof(list_item_t), MALLOC_CAP_SPIRAM);
    s_lv.items = heap_caps_calloc(LIST_MAX, sizeof(list_item_t), MALLOC_CAP_SPIRAM);
    const esp_timer_create_args_t ta = { .callback = hap_off, .name = "haptic" };
    esp_timer_create(&ta, &s_hap_timer);

    f13 = mk_font(13, &lv_font_montserrat_16);
    f15 = mk_font(15, &lv_font_montserrat_16);
    f20 = mk_font(20, &lv_font_montserrat_20);
    f22 = mk_font(22, &lv_font_montserrat_20);
    f26 = mk_font(26, &lv_font_montserrat_28);
    f60 = mk_font(60, &lv_font_montserrat_48);

    build_splash();
    build_main();
    build_settings();
    build_keyboard();
    build_wifi();
    build_moode();
    build_list();

    s_shield = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_shield);
    lv_obj_set_size(s_shield, 480, 480);
    lv_obj_add_flag(s_shield, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_shield, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_shield, shield_cb, LV_EVENT_ALL, NULL);

    lv_screen_load(scr_splash);
    if (g_cfg.ssid[0]) {
        lv_label_set_text(sp_status, "Csatlakozás…");
        lv_label_set_text(sp_sub, g_cfg.ssid);
    } else {
        lv_label_set_text(sp_status, "Nincs beállított Wi-Fi");
    }
    lv_timer_create(apply_timer, 200, NULL);
    lv_timer_t *ft = lv_timer_create(first_screen_cb, 1500, NULL);
    lv_timer_set_repeat_count(ft, 1);
}
