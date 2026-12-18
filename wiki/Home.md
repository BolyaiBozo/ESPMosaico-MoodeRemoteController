# moOde távvezérlő – ESP-Mosaico

Érintőképernyős távvezérlő a [moOde audio](https://moodeaudio.org/) lejátszóhoz, az Espressif ESP-Mosaico lapjára.

<img src="images/foto/foto-lejatszo.jpg" width="420" alt="A távvezérlő lejátszás közben">

## Tartalom

**Elindulás**
- [[Hardver]] – a lap, verziók, gombok, táp, soros log
- [[Fejlesztői környezet|Fejlesztői-környezet]] – ESP-IDF telepítése Windows alatt
- [[Fordítás és feltöltés|Fordítás-és-feltöltés]] – build, letöltő mód, flash, monitor
- [[BSP kijelzőjavítás|BSP-kijelzőjavítás]] – kötelező javítás a Mosaico BSP-ben

**Használat**
- [[Kezelés]] – érintési zónák, gombok, beállítások, lefordítás
- [[moOde felület|moOde-felület]] – a használt moOde-parancsok és válaszok

**Fejlesztés**
- [[Felépítés]] – modulok, taszkok, szálkezelés
- [[Hibaelhárítás]] – a fejlesztés közben előjött hibák és megoldásuk
- [[Ütemterv]]

## Röviden

| | |
|---|---|
| Lap | ESP-Mosaico V1.2, ESP32-S31 |
| Kijelző | 2,16" 480×480 AMOLED, érintős |
| Keretrendszer | ESP-IDF release/v6.2, Mosaico BSP, LVGL 9 |
| moOde | 10.3.8-on tesztelve, HTTP-felületen keresztül |
| Verzió | v0.2.1 |
