# Felépítés

## Modulok

| Fájl | Feladat |
|---|---|
| `main.c` | NVS, beállítások betöltése, táp, motor, kijelző, modulok indítása |
| `ui.c` | LVGL felület: induló, lejátszó, beállítások, Wi-Fi-lista, billentyűzet, moOde-cím |
| `moode.c` | moOde-kliens taszk: mDNS-feloldás, parancssor, `get_currentsong` lekérdezés |
| `cover.c` | borító-taszk: letöltés, JPEG-dekódolás, 200×200-as borító és 480×480-as elmosott háttér |
| `wifi_mgr.c` | Wi-Fi: csatlakozás, újrapróbálás, keresés |
| `imu.c` | lefordítás-érzékelés a BMI270-nel |
| `settings.c` | SSID, jelszó, moOde-cím az NVS-ben (`moode_rc` névtér) |
| `logo_img.c` | a logó ARGB8888 képként (SVG-ből generálva) |
| `fonts/inter_sb.ttf` | beágyazott betűtípus, futás közben renderelve (LVGL Tiny TTF) |

## Taszkok

| Taszk | Mit csinál |
|---|---|
| LVGL (BSP) | rajzolás, érintés, `apply_timer` 200 ms-onként |
| `moode` | 1 mp-enként lekérdez, elküldi a parancsokat |
| `cover` | borító feldolgozása, ha a `coverurl` változik |
| `imu` | 200 ms-onként gyorsulás |
| `wifi_scan` | ideiglenes, a hálózatkeresés idejére |

## Szálkezelés

Az LVGL-objektumokat **csak az LVGL taszk** módosítja. A többi taszk csak „postáz”:

- `ui_on_wifi_state()`, `ui_on_moode_state()`, `ui_on_cover()` egy mutex alatt bemásolja az adatot,
  és beállít egy jelzőt;
- az LVGL taszkban futó `apply_timer` 200 ms-onként átveszi és megjeleníti.

Így nincs szükség `bsp_display_lock()`-ra a háttértaszkokban, és nem lehet holtpont.

A felületről jövő parancsok egy FreeRTOS-sorba kerülnek (`moode_cmd()`), a `moode` taszk küldi el őket,
majd azonnal frissíti az állapotot. A hangerőt húzás közben legfeljebb 150 ms-onként küldi.

## Betűk

Az LVGL beépített Montserrat betűi nem tartalmazzák az ő, ű betűt. Ezért az Inter SemiBold be van ágyazva
(TrueType-ra alakítva, latin + Latin-1 + Latin Extended-A, kb. 52 KB), és a Tiny TTF futás közben rendereli.
Az LVGL-ikonok (`LV_SYMBOL_*`) a Montserratból jönnek tartalék betűként (`font->fallback`).

## Borító

1. A `moode` taszk észreveszi, hogy változott a `coverurl`, és szól a `cover` taszknak.
2. Letöltés PSRAM-ba (max. 2 MB), csak JPEG.
3. `esp_jpeg` dekódolás RGB888-ba, 1/2, 1/4, 1/8 kicsinyítéssel (a legkisebb, ami még ≥ 200 px).
4. Középső négyzet → 200×200 RGB565 borító.
5. 24×24-es átlag → bilineáris nagyítás 480×480-ra (ez az elmosás), sötétítés, vignetta.
6. Két pufferkészlet váltakozik, hogy a megjelenített kép ne íródjon felül.

## Partíciók

| Név | Méret |
|---|---|
| nvs | 24 KB |
| phy_init | 4 KB |
| factory | 4 MB |
