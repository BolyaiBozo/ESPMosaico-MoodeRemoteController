# Hardver

## ESP-Mosaico

| Rész | Típus |
|---|---|
| Processzor | ESP32-S31 (ESP32-S31NRV16), kétmagos 32 bites RISC-V, 320 MHz |
| Flash | 16 MB SPI NOR (program) + 128 MB SPI NAND (adatok) |
| PSRAM | a bootlog szerint 32 MB (`Found 32MB PSRAM device`) |
| Kijelző | 2,16" 480×480 AMOLED, CO5300 vezérlő, QSPI |
| Érintés | CST9220, I2C |
| Szenzorok | BMI270 (6 tengely), 2× BMM150 magnetométer |
| Egyéb | rezgőmotor, hangszóró, mikrofon, 65 mAh akku |
| Vezeték nélküli | Wi-Fi 6 **csak 2,4 GHz**, Bluetooth 5.4, 802.15.4 |

A kijelző kb. 39 × 39 mm, vagyis kb. 12 px/mm. Egy 72 px-es gomb kb. 6 mm.

## Melyik verzió van nálam?

A lapon nincs felirat a verzióról. A **töltésjelző LED** színéből lehet tudni:

| Verzió | Töltés közben | Feltöltve |
|---|---|---|
| **V1.2** | narancs | fehér |
| V1.0 | piros | zöld |

A V1.2-ből kikerült a programozható narancs LED és a 3,3 V-os tápjelző LED is.

A BSP futás közben az eFuse-ból olvassa a verziót (`BLOCK_USR_DATA`). A mi lapunkon `02 01`
áll, ami a logban így jelenik meg: `Hardware version: v1.2 (variant=v1.2)`. Ellenőrzés (csak olvas!):

```powershell
espefuse.py -p COM7 summary
```

> ⚠️ Soha ne futtass olyan `espefuse` parancsot, amiben `burn` szerepel – az véglegesen ír a chipbe.

A V1.0 és V1.2 között fel van cserélve az LCD_RST és az LCD_SCL láb, ezért fontos, hogy a BSP jól ismerje fel.

## Gombok és táp

- **POWER:** egy külön kapcsoló-IC-t vezérel. **USB-ről táplálva a lap nem kapcsolható ki**, a gomb ilyenkor
  újraindítja a programot. Kikapcsoláshoz húzd ki az USB-t, és nyomd meg a POWER-t.
- **BOOT:** a CoreBoard hátoldalán. Letöltő módhoz kell (lásd [[Fordítás és feltöltés|Fordítás-és-feltöltés]]).
- **Function gomb:** egyelőre nincs funkciója a firmware-ben.

## Soros log (USB–soros átalakítóval)

A saját firmware a logot a belső UART-ra írja, nem az USB-C-re. Olvasásához egy 3,3 V-os USB–soros
átalakító kell (pl. FT232, CP2102, CH340). A BaseBoard hátoldalán GND, BOOT, RST, RX, TX, 5V pontok vannak.

| Átalakító | Mosaico |
|---|---|
| GND | GND |
| RX | TX |

Csak ezt a kettőt kösd be. Az átalakító **TX** és **VCC/5V** lábát ne – így akkor sem jut feszültség
a Mosaicóba, ha az átalakító 5 V-os módban van. Ha van rajta 3.3V/5V jumper, tedd 3,3 V-ra.

```powershell
idf.py -p COM12 monitor      # COM12 = az átalakító portja
```

Az indulási log megnézéséhez a monitor futása közben nyomd meg a POWER-t.
