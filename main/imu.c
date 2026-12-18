/*
 * Lefordítás: ha a Mosaicót kijelzővel lefelé teszed, szünetel a lejátszás;
 * ha visszafordítod, folytatódik (csak ha a lefordítás állította meg).
 */
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "bsp/esp_mosaico.h"
#include "app.h"

static const char *TAG = "imu";

/* +1: kijelzővel felfelé z ~ +1 g. Ha a logban felfelé fordítva z ~ -1, írd -1-re. */
#define IMU_UP_SIGN     1.0f
#define FLIP_RESUME     1       /* visszafordításra folytassa-e */

static void imu_task(void *arg)
{
    if (bsp_imu_init() != ESP_OK) {
        ESP_LOGW(TAG, "IMU init hiba, a lefordítás nem működik");
        vTaskDelete(NULL);
    }
    bsp_imu_config_t cfg = BSP_IMU_CONFIG_DEFAULT();
    if (bsp_imu_start(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "IMU indítási hiba");
        vTaskDelete(NULL);
    }
    int down = 0, up = 0, logs = 0;
    float px = 0, py = 0, pz = 0;
    bool have_prev = false;
    bool paused_by_flip = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(200));
        float x, y, z;
        if (bsp_imu_get_accel(&x, &y, &z) != ESP_OK) {
            continue;
        }
        if (logs < 5) {
            logs++;
            ESP_LOGI(TAG, "gyorsulás: x=%.2f y=%.2f z=%.2f g", x, y, z);
        }
        float zu = z * IMU_UP_SIGN;
        bool face_down = zu < -0.8f && fabsf(x) < 0.45f && fabsf(y) < 0.45f;
        bool face_up = zu > 0.5f;
        down = face_down ? down + 1 : 0;
        up = face_up ? up + 1 : 0;

        /* kikapcsolt kijelzőnél: felemelés / megmozdítás ébreszt */
        if (have_prev && !ui_screen_is_on() && !face_down) {
            float d = fabsf(x - px) + fabsf(y - py) + fabsf(z - pz);
            if (d > 0.25f) {
                ESP_LOGI(TAG, "mozgás (%.2f g) -> ébresztés", d);
                ui_request_wake();
            }
        }
        px = x;
        py = y;
        pz = z;
        have_prev = true;

        if (down == 5) {                    /* 1 mp-ig lefelé */
            ESP_LOGI(TAG, "lefordítva (z=%.2f)", z);
            ui_request_sleep();
            if (moode_is_playing()) {
                moode_cmd("pause");
                paused_by_flip = true;
                haptic(60);
            }
        }
        if (up == 3 && paused_by_flip) {    /* 0,6 mp-ig újra felfelé */
            paused_by_flip = false;
            if (FLIP_RESUME) {
                ESP_LOGI(TAG, "visszafordítva, folytatás");
                moode_cmd("play");
                haptic(25);
            }
        }
    }
}

void imu_start(void)
{
    xTaskCreate(imu_task, "imu", 3072, NULL, 3, NULL);
}
