# Fejlesztői környezet (Windows)

## 1. ESP-IDF telepítése

Az ESP32-S31-et csak az ESP-IDF **6.1 és újabb** ismeri, a Mosaico BSP pedig **6.2-t** kér
(`esp-mosaico-bsp depends on idf (>=6.2)`). A BSP-t a CI-ban `espressif/idf:release-v6.2` képpel fordítják,
ezért mi is a **release/v6.2** ágat használjuk.

1. Telepítsd az **EIM**-et (ESP-IDF Installation Manager): `winget install Espressif.EIM`
2. EIM → **New Installation → Custom Installation** → **v6.2-beta1** (vagy ha már van, v6.2).
   Az opcionális csomagok közül egyik sem kell, a **core** elég.
3. Állítsd át az ESP-IDF-et a release ágra (az IDF PowerShell ablakban):

```powershell
cd $env:IDF_PATH
git fetch origin release/v6.2
git checkout -B release-v6.2 FETCH_HEAD
git submodule update --init --recursive
python tools\idf_tools.py install
git status          # első sor: On branch release-v6.2
```

Ezután zárd be és nyisd meg újra az IDF PowerShell ablakot. A parancsikon neve továbbra is
„v6.2-beta1” marad, de a tartalom már a release ág.

> Az `idf.py --version` ilyenkor is `v6.2-beta1`-et írhat (a `version.txt` miatt). A valódi állapotot a
> `git describe --tags` mutatja.

## 2. Windows Defender kizárás

A fordítás több ezer fájlt ír, a Defender pedig zárolja őket, emiatt `Permission denied` hibák jönnek.
Windows-biztonság → Vírus- és veszélyvédelem → Beállítások kezelése → Kizárások → **Mappa**:

- `C:\esp`
- `C:\Espressif`

## 3. Mappák

```text
C:\esp\projektek\
├── esp-mosaico-bsp\
└── ESPMosaico-MoodeRemoteController\
```

```powershell
cd C:\esp\projektek
git clone --recursive https://github.com/esp-mosaico/esp-mosaico-bsp.git
```

Utána végezd el a [[BSP kijelzőjavítás|BSP-kijelzőjavítás]]t.

## Hasznos tudnivalók

- **Minden parancs az IDF PowerShell ablakban** fusson (a sor elején `(venv)` látszik).
- Az útvonalakban ne legyen szóköz vagy ékezet.
- **UTF-8:** a Windows PowerShell 5 `Get-Content` / `Set-Content` parancsa alapból nem UTF-8-ként
  olvas és ír. Ékezetes forrásfájlt (pl. `ui.c`) ne szerkessz így, mert elrontja a feliratokat.
