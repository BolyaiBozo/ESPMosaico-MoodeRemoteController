# Feltöltés a GitHubra

## 1. A tároló (kód + README)

A `repo` mappa tartalma kerül a tároló gyökerébe.

```powershell
cd C:\esp\projektek\ESPMosaico-MoodeRemoteController          # ide másold a repo mappa tartalmát
git init
git add .
git commit -m "moOde távvezérlő v0.2"
git branch -M main
git remote add origin https://github.com/BolyaiBozo/ESPMosaico-MoodeRemoteController.git
git push -u origin main
```

A `.gitignore` kihagyja a `build`, `managed_components`, `sdkconfig` és `dependencies.lock` fájlokat.
Ha a projektmappában már van `sdkconfig`, az nem kerül fel – mindenki a `sdkconfig.defaults`-ból indul.

## 2. A wiki

A GitHub a wikit csak akkor hozza létre, ha a weben legalább egy oldalt elmentettél:
tároló → **Wiki** → **Create the first page** → **Save page** (a tartalom mindegy, felülírjuk).

Utána:

```powershell
cd C:\esp
git clone https://github.com/BolyaiBozo/ESPMosaico-MoodeRemoteController.wiki.git
# másold bele a wiki mappa tartalmát (az images mappával együtt), írd felül a Home.md-t
cd ESPMosaico-MoodeRemoteController.wiki
git add .
git commit -m "Wiki: dokumentáció"
git push
```
