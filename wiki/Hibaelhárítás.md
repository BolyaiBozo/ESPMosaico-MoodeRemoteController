# Hibaelhárítás

A fejlesztés közben előjött hibák és megoldásuk.

## Fordítás

| Hiba | Megoldás |
|---|---|
| `no versions of idf match >=6.2.0` | A BSP ESP-IDF 6.2-t kér – lásd [[Fejlesztői környezet|Fejlesztői-környezet]]. |
| `Permission denied (13)` … `.cdep` | Windows-fájlzárolás. Defender-kizárás (`C:\esp`, `C:\Espressif`), újrafuttatás, vagy `ninja -C build -j 1`. |
| `format-truncation` hiba | `main/CMakeLists.txt`: `target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-format-truncation)` |
| `conflicting types for 'poll'` | Névütközés a lwIP `poll()`-jával – a függvényünk neve `moode_poll`. |
| `implicit declaration of 'lv_image_cache_drop'` | Nem nyilvános LVGL-függvény; helyette `lv_image_set_src(img, NULL)`, majd az új kép. |
| menuconfig a BSP mappájában hibázik | A menuconfigot a projekt mappájában kell futtatni, nem a komponensben. |

## Feltöltés

| Hiba | Megoldás |
|---|---|
| `Could not open COM7` | A lap nincs letöltő módban (BOOT nyomva + POWER). |
| A monitor nem találja a portot feltöltés után | A letöltő mód portja eltűnik, amikor a program elindul. A log az UART-on van – lásd [[Hardver]]. |
| A hello_world-nél nincs kiírás | Az USB CDC konzol ezen a chipen nem választható, a log az UART-ra megy. |

## Futás

| Tünet | Ok / megoldás |
|---|---|
| Sötét kijelző, a program fut | [[BSP kijelzőjavítás|BSP-kijelzőjavítás]] |
| A rezgőmotor folyamatosan megy | `bsp_motor_set_strength()` PWM-módban elindítja a motort – utána `bsp_motor_set(false)` kell (v0.2-ben javítva). |
| A POWER gomb nem kapcsol ki | USB-ről táplálva nem lehet kikapcsolni – ez a hardver tulajdonsága. |
| „A moOde nem érhető el” | Ellenőrizd a címet (Beállítások → moOde), és hogy a `http://moode.local/command/?cmd=get_currentsong` válaszol-e böngészőből. |
| `&amp;amp;` a címben | A moOde HTML-kóddal küldi a különleges karaktereket – v0.2.1-ben javítva. |
| Üres cím/előadó | A moOde-ban a **Metadata file** ki van kapcsolva. |
| Nincs borító | PNG-borító (pl. a moOde alapértelmezettje) – a v0.2 csak JPEG-et jelenít meg. |
| Fel van cserélve a piros és a kék a borítón | `cover.c` `rgb565()`: a `p[0]` és `p[2]` sorrendjét kell megcserélni. |
| Fordítva működik a lefordítás | `imu.c`: `IMU_UP_SIGN` = `-1.0f` |
| `TE window too small` a logban | Lassú képkocka-küldés, lásd [[BSP kijelzőjavítás|BSP-kijelzőjavítás]]. Ártalmatlan. |

## Ártalmatlan figyelmeztetések

```text
W ledc: GPIO 60 is not usable, maybe conflict with others
W gpio: conflict found for GPIO[60]
E gpio: gpio_install_isr_service(568): GPIO isr service already installed
W esp_lvgl:touch: LV_USE_GESTURE_RECOGNITION is disabled
```
