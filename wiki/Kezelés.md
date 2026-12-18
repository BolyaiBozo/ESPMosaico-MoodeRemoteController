# Kezelés

## Lejátszó

| A készüléken | Látványterv |
|:---:|:---:|
| <img src="images/foto/foto-lejatszo.jpg" width="320" alt="Lejátszó fotó"> | <img src="images/lejatszo.png" width="320" alt="Lejátszó terv"> |

| Mozdulat | Hatás |
|---|---|
| Koppintás középen (a borítón) | lejátszás / szünet |
| **Hosszan (0,6 mp)** nyomva középen | stop, rezgéssel és „Leállítva” felirattal |
| Húzás a **belső** gyűrűn | tekerés a számban – elengedéskor ugrik |
| Húzás a **külső** gyűrűn | hangerő, 5 %-onként rezgő „kattanással” |
| Bal felső sarok | némítás be/ki |
| Jobb felső sarok | beállítások |
| Bal alsó sarok | előző szám (3 mp után előbb a szám elejére) |
| Jobb alsó sarok | következő szám |
| Kijelzővel lefelé letéve (1 mp) | szünet; visszafordítva folytatja |

## Érintési zónák

![Érintési zónák](images/zonak.png)

A gyűrűk vékonyak, ujjal nehéz eltalálni őket. Ezért **a lenyomás helye dönti el a módot**,
és húzás közben az ujj már bárhová mehet:

- a borítón belül (sugár < 100 px): lejátszás/szünet
- 100–147 px: tekerés
- 147 px-től a szélig: hangerő
- sarkok: gombok

| Tekerés | Hangerő |
|---|---|
| ![Tekerés](images/tekeres.png) | ![Hangerő](images/hangero.png) |

## Webrádió

![Rádió](images/radio.png)

Rádiónál felül az állomás neve, alatta az éppen szóló szám, a belső gyűrű szaggatott „ÉLŐ” sáv,
lent a formátum és a bitráta. Tekerni nem lehet.

## Beállítások

| Beállítások | Wi-Fi | moOde |
|:---:|:---:|:---:|
| <img src="images/foto/foto-beallitasok.jpg" width="240" alt="Beállítások"> | <img src="images/foto/foto-wifi.jpg" width="240" alt="Wi-Fi-lista"> | <img src="images/foto/foto-moode.jpg" width="240" alt="moOde címe"> |

A jelszót a billentyűzettel kell megadni (a látványterv szerint):

<img src="images/billentyuzet.png" width="240" alt="Billentyűzet">

- **Wi-Fi:** a lap megkeresi a hálózatokat (csak 2,4 GHz). Válassz, add meg a jelszót, majd ✓.
- **moOde lejátszó:** `moode.local` vagy kézzel megadott név/IP. A nevet jegyzi meg, minden csatlakozáskor
  újra feloldja, így nem baj, ha a moOde IP-címe változik.

> A billentyűzet jelenleg angol QWERTY kiosztású (az LVGL alapbillentyűzete). A terv magyar QWERTZ-t mutat.

## Induláskor

<img src="images/foto/foto-indulas.jpg" width="300" alt="Induló képernyő">

- Ha nincs beállított Wi-Fi, 1,5 mp után megjelenik a hálózatlista.
- Ha a mentett Wi-Fi kb. 30 mp-ig nem érhető el, a lap magától felajánlja a hálózatlistát,
  és közben a háttérben tovább próbálkozik.
- Ha a Wi-Fi megvan, de a moOde nem érhető el, a lejátszó ezt írja ki: „A moOde nem érhető el”.

## Lefordítás beállítása

`main/imu.c`:

- `IMU_UP_SIGN`: ha fordítva működik (felfelé fordítva szünetel), írd `-1.0f`-re.
  Induláskor a log 5 sorban kiírja a gyorsulást (`gyorsulás: x=… y=… z=…`); felfelé fordítva a z-nek kb. +1-nek kell lennie.
- `FLIP_RESUME`: `0`, ha visszafordításra ne folytassa.
