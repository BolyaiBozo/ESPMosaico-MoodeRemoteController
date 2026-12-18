# BSP kijelzőjavítás

## A tünet

A kijelző sötét marad, pedig a program fut. A logban ez látszik:

```text
E spi_master: check_trans_valid(1290): txdata transfer > host maximum
E lcd_panel.io.spi: panel_io_spi_tx_color(384): spi transmit (queue) color failed
E co5300_spi: panel_co5300_draw_bitmap(313): send color data failed
E esp_lvgl:bridge_v9: Draw bitmap failed: ESP_ERR_INVALID_ARG
```

## Az ok

A BSP `onboard/display.c` fájljában a QSPI-busz legnagyobb átviteli mérete csak néhány sornyi adat:

```c
BSP_LCD_H_RES * BSP_LCD_DMA_CHUNK_LINES * BSP_LCD_BITS_PER_PIXEL / 8
```

Az LVGL-illesztő (`esp_lvgl_adapter`) ennél nagyobb darabokat küld, ezért minden képkocka küldése elutasításra
kerül. Valószínűleg a frissen letöltött illesztő újabb, mint amivel a BSP-t tesztelték.

## A javítás

A maximumot egy teljes képkockára emeljük:

```powershell
$f = "C:\esp\projektek\esp-mosaico-bsp\components\esp-mosaico-bsp\onboard\display.c"
(Get-Content $f) -replace 'BSP_LCD_H_RES \* BSP_LCD_DMA_CHUNK_LINES \* BSP_LCD_BITS_PER_PIXEL / 8\)', 'BSP_LCD_H_RES * BSP_LCD_V_RES * BSP_LCD_BITS_PER_PIXEL / 8)' | Set-Content $f
Select-String -Path $f -Pattern "BSP_LCD_V_RES \* BSP_LCD_BITS_PER_PIXEL"
```

Az utolsó parancs kiírja a módosított sort. (A `display.c` csak ASCII karaktert tartalmaz, így a PowerShelles
csere itt biztonságos.)

> A BSP tároló frissítése (`git pull`) után a javítást újra el kell végezni.

## Mellékhatás

A logban ilyen figyelmeztetés jön:

```text
W esp_lvgl:te: TE window too small (tx=221125us, window=150949us)
```

Egy teljes képkocka kiküldése kb. 0,2 mp. A felület működik, de nagy területű változásnál (pl. borítóváltás)
lassabb a frissítés. Ennek javítása az [[Ütemterv]]ben szerepel.
