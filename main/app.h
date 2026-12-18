#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#define APP_VERSION "0.4"

/* ---- Beállítások (NVS) ---- */
typedef struct {
    char ssid[33];
    char pass[65];
    char host[64];          /* pl. "moode.local" vagy "192.168.0.103" */
    uint8_t scr;            /* kijelző-időzítés: SCR_PRESETS index */
    char recent[5][72];     /* legutóbb választott rádióállomások, a legfrissebb elöl */
} app_cfg_t;

extern app_cfg_t g_cfg;
void settings_load(void);
void settings_save(void);
void settings_recent_push(const char *station);

/* ---- Wi-Fi ---- */
typedef enum { WIFI_ST_IDLE, WIFI_ST_CONNECTING, WIFI_ST_CONNECTED, WIFI_ST_FAILED } wifi_st_t;
typedef struct { char ssid[33]; int8_t rssi; bool secure; } wifi_net_t;

void wifi_mgr_init(void);
void wifi_mgr_connect(const char *ssid, const char *pass);
wifi_st_t wifi_mgr_state(void);
int8_t wifi_mgr_rssi(void);
int wifi_mgr_scan(wifi_net_t *out, int max);    /* blokkol: ne az LVGL taszkból hívd */
void wifi_mgr_power_save(bool on);

/* ---- moOde ---- */
typedef struct {
    bool reachable;
    char title[128];
    char artist[96];
    char album[128];
    char file[192];
    char coverurl[256];
    char encoded[48];
    char bitrate[24];
    char state[8];          /* play / pause / stop */
    int volume;
    bool mute;
    int elapsed;
    int duration;
    bool is_radio;
} moode_state_t;

void moode_start(void);
void moode_cmd(const char *fmt, ...);
void moode_rehost(void);
const char *moode_ip(void);
bool moode_is_playing(void);
void moode_set_active(bool active);     /* kikapcsolt kijelzőnél nem kérdez le */

/* ---- Listák: lejátszási sor, rádióállomások, mentett listák ---- */
typedef enum { LIST_QUEUE, LIST_RADIO, LIST_PLAYLISTS } list_kind_t;
#define LIST_MAX 260                    /* egyszerre ennyi elem lehet a képernyőn */
typedef struct {
    char name[72];                      /* cím / állomás / lista neve */
    char sub[56];                       /* előadó (sor) */
    int pos;                            /* helye a sorban (0-tól) */
} list_item_t;
typedef struct {
    list_kind_t kind;
    bool ok;                            /* sikerült-e lekérni */
    int count;                          /* elemek száma az items-ben */
    int total;                          /* sor: teljes hossz */
    int cur;                            /* sor: éppen szóló elem helye, -1: nincs */
    list_item_t *items;                 /* PSRAM, LIST_MAX elem */
} list_data_t;
typedef enum {
    ACT_RADIO_NEXT, ACT_RADIO_NOW,      /* állomás: a mostani szám után / azonnal */
    ACT_PL_NEXT, ACT_PL_NOW,            /* mentett lista: a mostani szám után / sor cseréje */
} list_act_t;
void moode_list_request(list_kind_t kind);              /* eredmény: ui_on_list() */
void moode_list_watch(bool on, list_kind_t kind);       /* nyitott listánál figyeli a sort */
void moode_list_action(list_act_t act, const char *name);

/* ---- Borító, IMU ---- */
void cover_start(void);
void cover_request(const char *coverurl);
void imu_start(void);

/* ---- Felület ---- */
void ui_init(void);
void ui_on_wifi_state(wifi_st_t st);               /* bármely taszkból hívható */
void ui_on_moode_state(const moode_state_t *s);    /* bármely taszkból hívható */
void ui_on_list(const list_data_t *d);             /* bármely taszkból hívható */
void ui_on_queue_cur(int cur);                      /* a sorban továbblépett */
void ui_on_cover(const lv_image_dsc_t *cover, const lv_image_dsc_t *bg);  /* NULL: nincs borító */
void haptic(int ms);
void ui_request_wake(void);      /* bármely taszkból: kijelző be */
void ui_request_sleep(void);     /* bármely taszkból: kijelző ki */
bool ui_screen_is_on(void);

extern const lv_image_dsc_t img_logo;
