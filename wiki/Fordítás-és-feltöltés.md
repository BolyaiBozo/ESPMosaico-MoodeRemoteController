# Fordítás és feltöltés

## Fordítás

```powershell
cd C:\esp\projektek\ESPMosaico-MoodeRemoteController
idf.py set-target esp32s31     # csak először
idf.py build
```

Az első fordítás letölti a függőségeket (LVGL, mDNS, cJSON, esp_jpeg), ez több percig tart.

Ha `Permission denied` hiba jön, futtasd újra az `idf.py build`-et, vagy fordíts egy szálon:

```powershell
ninja -C build -j 1
```

## Letöltő mód

A saját firmware nem kezeli az USB-s automatikus letöltést, ezért minden feltöltés előtt kézzel kell
letöltő módba tenni a lapot:

1. Kapcsold ki (USB-ről nem lehet: húzd ki a kábelt, és nyomd meg a POWER-t, ha még megy).
2. Tartsd nyomva a **BOOT** gombot (a CoreBoard hátoldalán).
3. Dugd vissza a kábelt, vagy nyomd meg röviden a **POWER**-t.
4. Engedd el a BOOT-ot.

Ekkor megjelenik egy COM port (nálunk COM7). Megnézni:

```powershell
[System.IO.Ports.SerialPort]::GetPortNames()
```

vagy Eszközkezelő → **Portok (COM és LPT)**.

## Feltöltés

```powershell
idf.py -p COM7 flash
```

Sikeres, ha a végén `Hash of data verified.` és `Hard resetting...` áll. Utána nyomd meg a POWER-t.

## Log

A logot USB–soros átalakítón keresztül lehet olvasni (lásd [[Hardver]]):

```powershell
idf.py -p COM12 monitor
```

Kilépés: **Ctrl+]**. Fájlba mentés: **Ctrl+T**, majd **Ctrl+L**.

## Gyári firmware visszaállítása

A [mosaico.ai Firmware](https://mosaico.ai/en/firmware) oldalán, Chrome-ból, USB-n. Letöltő módba
ugyanígy kell tenni a lapot. A saját firmware feltöltése törli a gyári Vibe Mode-ot.
