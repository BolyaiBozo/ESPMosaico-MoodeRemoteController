#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#define APP_VERSION "0.3"

/* ---- Beállítások (NVS) ---- */
typedef struct {
    char ssid[33];
    char pass[65];
    char host[64];          /* pl. "moode.local" vagy "192.168.0.103" */
    uint8_t scr;            /* kijelző-időzítés: SCR_PRESETS index */
} app_cfg_t;

extern app_cfg_t g_cfg;
void settings_load(void);
void settings_save(void);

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

/* ---- Borító, IMU ---- */
void cover_start(void);
void cover_request(const char *coverurl);
void imu_start(void);

/* ---- Felület ---- */
void ui_init(void);
void ui_on_wifi_state(wifi_st_t st);               /* bármely taszkból hívható */
void ui_on_moode_state(const moode_state_t *s);    /* bármely taszkból hívható */
void ui_on_cover(const lv_image_dsc_t *cover, const lv_image_dsc_t *bg);  /* NULL: nincs borító */
void haptic(int ms);
void ui_request_wake(void);      /* bármely taszkból: kijelző be */
void ui_request_sleep(void);     /* bármely taszkból: kijelző ki */
bool ui_screen_is_on(void);

extern const lv_image_dsc_t img_logo;
