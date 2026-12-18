/*
 * moOde távvezérlő - ESP-Mosaico
 */
#include "nvs_flash.h"
#include "esp_log.h"
#include "bsp/esp_mosaico.h"
#include "app.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_LOGI(TAG, "moOde távvezérlő v%s", APP_VERSION);

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    settings_load();

    bsp_power_init();
    bsp_motor_init();
    bsp_motor_set_strength(80);
    bsp_motor_set(false);       /* az erősség beállítása PWM-módban elindítja a motort */

    lv_display_t *disp = bsp_display_start();
    if (!disp) {
        ESP_LOGE(TAG, "A kijelző nem indult el");
        return;
    }
    bsp_display_on();
    bsp_display_brightness_set(80);

    if (bsp_display_lock(-1)) {
        lv_indev_t *indev = bsp_display_get_input_dev();
        if (indev) {
            lv_indev_set_long_press_time(indev, 600);   /* Stop: 0,6 mp nyomás */
        }
        ui_init();
        bsp_display_unlock();
    }

    wifi_mgr_init();
    moode_start();
    cover_start();
    imu_start();
}
