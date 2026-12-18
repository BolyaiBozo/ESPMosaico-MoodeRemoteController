# moOde távvezérlő – ESP-Mosaico

Érintőképernyős, kézbe vehető távvezérlő a [moOde audio](https://moodeaudio.org/) zenelejátszóhoz,
az Espressif **ESP-Mosaico** fejlesztőlapjára (ESP32-S31, 2,16" 480×480 AMOLED).

<p align="center">
  <img src="docs/images/foto/foto-lejatszo.jpg" width="440" alt="A távvezérlő lejátszás közben, a borítóval">
</p>

| Indulás | Beállítások | Wi-Fi | moOde |
|:---:|:---:|:---:|:---:|
| <img src="docs/images/foto/foto-indulas.jpg" width="190" alt="Induló képernyő"> | <img src="docs/images/foto/foto-beallitasok.jpg" width="190" alt="Beállítások"> | <img src="docs/images/foto/foto-wifi.jpg" width="190" alt="Wi-Fi-lista"> | <img src="docs/images/foto/foto-moode.jpg" width="190" alt="moOde címe"> |

<details>
<summary>Látványterv</summary>

![Képernyők (látványterv)](docs/images/kepernyok.png)

</details>

## Mit tud

- **Lejátszás/szünet** a kijelző közepére koppintva, **stop** hosszan (0,6 mp) nyomva, rezgő visszajelzéssel.
- **Két gyűrű a borító körül:** a belső a szám pozíciója (húzva bele lehet tekerni),
  a külső a hangerő (húzva állítható, 5 %-onként „kattan”).
- **Sarokgombok:** némítás, beállítások, előző, következő szám.
- **Borítókép** középen kör alakban, mögötte elmosott, sötétített háttérként.
- **Webrádió:** állomásnév, éppen szóló szám, „ÉLŐ” jelzés, formátum és bitráta.
- **Lefordítás:** kijelzővel lefelé letéve szünetel, visszafordítva folytatja.
- **Beállítások a készüléken:** Wi-Fi-hálózatlista és billentyűzet, moOde címe
  (`moode.local` vagy kézzel megadott név/IP). A nevet jegyzi meg, így nem baj, ha az IP változik.
- Ha a Wi-Fi kb. 30 mp-ig nem érhető el, magától felajánlja a hálózatlistát,
  közben a háttérben tovább próbálkozik.
- **Energiatakarékosság:** tétlenség után sötétít, majd kikapcsolja a kijelzőt, leállítja a lekérdezést,
  és a Wi-Fi-t takarékos módba teszi. Érintésre vagy felemelésre ébred (az ébresztő érintés nem indít el semmit).
- Magyar ékezetes betűk mindenhol (beágyazott Inter betűtípus).

## Hardver

| | |
|---|---|
| Lap | ESP-Mosaico **V1.2** (CoreBoard + BaseBoard) |
| Processzor | ESP32-S31, kétmagos RISC-V, 320 MHz |
| Memória | 16 MB flash, PSRAM (a mi lapunkon 32 MB-ot jelzett) |
| Kijelző | 2,16" 480×480 AMOLED, CO5300 (QSPI), CST9220 érintés |
| Egyéb | BMI270 gyorsulásmérő, rezgőmotor, 65 mAh akku |
| Hálózat | Wi-Fi (csak 2,4 GHz) |

Részletek: [Hardver](../../wiki/Hardver) a wikiben.

## Gyors kezdés

**Kell hozzá:** ESP-IDF **release/v6.2** (Windows alatt az EIM telepítővel), az
[esp-mosaico-bsp](https://github.com/esp-mosaico/esp-mosaico-bsp) tároló, és egy moOde-lejátszó
a hálózaton bekapcsolt **Metadata file** beállítással.

```text
projektek/
├── esp-mosaico-bsp/      ← git clone https://github.com/esp-mosaico/esp-mosaico-bsp.git
└── ESPMosaico-MoodeRemoteController/   ← git clone https://github.com/BolyaiBozo/ESPMosaico-MoodeRemoteController.git
```

1. **BSP kijelzőjavítás** (nélküle sötét marad a kijelző) – PowerShellben:
   ```powershell
   $f = "C:\esp\projektek\esp-mosaico-bsp\components\esp-mosaico-bsp\onboard\display.c"
   (Get-Content $f) -replace 'BSP_LCD_H_RES \* BSP_LCD_DMA_CHUNK_LINES \* BSP_LCD_BITS_PER_PIXEL / 8\)', 'BSP_LCD_H_RES * BSP_LCD_V_RES * BSP_LCD_BITS_PER_PIXEL / 8)' | Set-Content $f
   ```
   Miért kell: [BSP kijelzőjavítás](../../wiki/BSP-kijelzőjavítás).
2. **Fordítás** (ESP-IDF terminálban):
   ```powershell
   cd C:\esp\projektek\ESPMosaico-MoodeRemoteController
   idf.py set-target esp32s31
   idf.py build
   ```
3. **Feltöltés:** kapcsold ki a lapot, tartsd nyomva a hátoldali **BOOT** gombot, nyomd meg a
   **POWER**-t, engedd el a BOOT-ot, majd:
   ```powershell
   idf.py -p COM7 flash
   ```
4. **Első indítás:** a lap a Wi-Fi-listát mutatja – válaszd ki a hálózatot, add meg a jelszót.
   Utána megkeresi a `moode.local`-t, és megjelenik a lejátszó.

Lépésről lépésre, képekkel: [Fejlesztői környezet](../../wiki/Fejlesztői-környezet),
[Fordítás és feltöltés](../../wiki/Fordítás-és-feltöltés).

## Kezelés

![Érintési zónák](docs/images/zonak.png)

A kis kijelzőn a vékony gyűrűket ujjal nehéz eltalálni, ezért **a lenyomás helye dönti el a módot**,
utána az ujj szabadon mozoghat. Részletek: [Kezelés](../../wiki/Kezelés).

## moOde

A távvezérlő a moOde saját HTTP-felületét használja (`/command/?cmd=…`), az MPD 6600-as portjára
nincs szükség. Bekapcsolt képernyőnél másodpercenként lekéri a `get_currentsong`-ot.

| Funkció | Parancs |
|---|---|
| Állapot, cím, borító, idő | `get_currentsong` |
| Lejátszás / szünet / stop | `play`, `pause`, `stop` |
| Következő / előző | `next`, `previous` |
| Hangerő | `set_volume 62` |
| Némítás be/ki | `set_volume -mute` |
| Tekerés | `seekcur 20` |
| Lejátszási sor, ugrás | `status`, `playlistinfo 0:50`, `play 16` |
| Rádióállomások | `lsinfo RADIO`, `load "RADIO/<név>.pls" 0: +0` |
| Mentett listák | `listplaylists`, `load "<név>"`, `clear` |

moOde 10.3.8-on tesztelve. Részletek: [moOde felület](../../wiki/moOde-felület).

## Felépítés

| Fájl | Feladat |
|---|---|
| `main/main.c` | indítás: NVS, táp, kijelző, modulok |
| `main/ui.c` | LVGL felület: induló, lejátszó, lista, beállítások, Wi-Fi, billentyűzet |
| `main/moode.c` | moOde-kliens: lekérdezés, parancsok, listák, mDNS-feloldás |
| `main/cover.c` | borító letöltése, JPEG-dekódolás, elmosott háttér |
| `main/wifi_mgr.c` | Wi-Fi csatlakozás, újrapróbálás, hálózatkeresés |
| `main/imu.c` | lefordítás-érzékelés |
| `main/settings.c` | beállítások mentése (NVS) |

Részletek: [Felépítés](../../wiki/Felépítés).

## Állapot és tervek

**v0.4** – működik a lejátszás vezérlése, a hangerő, a tekerés, a borító, a Wi-Fi-beállítás, a lefordítás, a kijelző sötétítése és kikapcsolása, valamint a lejátszási sor, a rádióállomások és a mentett listák böngészése.

Tervben: mély alvás, PNG-borító, magyar QWERTZ billentyűzet,
több moOde felderítése a hálózaton, gyorsabb képernyőfrissítés. Lásd: [Ütemterv](../../wiki/Ütemterv).

Ha elakadsz: [Hibaelhárítás](../../wiki/Hibaelhárítás).

## Licencek

- A projekt kódja **Apache License 2.0** alatt érhető el – lásd [`LICENSE`](LICENSE).
- A logó (300B elektroncső) az [elektroncso.hu](https://elektroncso.hu) oldalé.
- `main/fonts/inter_sb.ttf`: [Inter](https://github.com/rsms/inter) SemiBold, SIL Open Font License 1.1
  (TrueType-ra alakítva, latin betűkre szűkítve) – lásd `main/fonts/OFL.txt`.
- A felhasznált ESP-IDF, LVGL és Espressif-komponensek a saját licencük alatt állnak.
