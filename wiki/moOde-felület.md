# moOde felület

A távvezérlő a moOde saját HTTP-felületét használja: `http://<moode>/command/?cmd=<parancs>`.
moOde **10.3.8**-on tesztelve.

## Előfeltétel: Metadata file

A `get_currentsong` a `/var/local/www/currentsong.txt` tartalmát adja vissza, amit a moOde csak akkor ír,
ha a **Metadata file** be van kapcsolva (régebbi verziókban: System Config → Local Services,
újabbakban: Audio Config → MPD Options). Kikapcsolva a válasz `{}`.

## Parancsok

| Funkció | Parancs | Válasz |
|---|---|---|
| Állapot | `get_currentsong` | JSON, lásd lent |
| Lejátszás | `play` | `{"state":"play"}` |
| Szünet | `pause` | |
| Stop | `stop` | `{"state":"stop"}` |
| Következő / előző | `next`, `previous` | `{"0":"OK"}` |
| Hangerő | `set_volume 62` | `{"volume":"62","muted":"no",…}` |
| Némítás be/ki | `set_volume -mute` | `{"volume":"20","muted":"yes",…}` |
| Tekerés | `seekcur 20` | |
| Vezérelhetőség | `get_volume` | `can_volume`, `can_mute`, `can_transport` |

Megjegyzések:

- A `vol.sh` a moOde 10-ben már nem működik (`ACK [5@0] {} Invalid word character`) – helyette `set_volume`.
- A `-mute` **kapcsoló**: ugyanaz a hívás némít és old fel. A hangerő értéke némítva is megmarad.
- A moOde az általa nem ismert parancsokat nyersen továbbadja az MPD-nek (pl. `seekcur`), ezért
  **a 6600-as MPD-portra nincs szükség**.
- A szóközt a parancsban `%20`-ként kell küldeni: `set_volume%20-mute`.

## get_currentsong – helyi szám

```json
{"file":"OSDISK/Stereo Test/LRMonoPhase4.flac","artist":"Koz","album":"Stereo Test",
 "title":"LR Channel And Phase","coverurl":"/coverart.php/OSDISK%2FStereo%20Test%2FLRMonoPhase4.flac",
 "track":"1","encoded":"FLAC 16/48 kHz, 2ch","bitrate":"168 kbps","outrate":"PCM 16/44.1 kHz, 2ch",
 "volume":"7","mute":"0","state":"play","elapsed":"2","duration":"39"}
```

## get_currentsong – webrádió

```json
{"file":"https://…/stream","artist":"Radio station","album":"Ancient FM - Mediaeval and Renaissance Music",
 "title":"Buxheimer Orgelbuch 185 - …","coverurl":"imagesw%2Fradio-logos%2FAncient%20FM%20-%20Mediaeval%20and%20Renaissance%20Music.jpg",
 "encoded":"MP3","bitrate":"128 kbps","volume":"7","mute":"0","state":"play","elapsed":"413","duration":"0"}
```

- **Rádió felismerése:** `artist` = `"Radio station"` vagy a `file` `http`-vel kezdődik, és `duration` = `"0"`.
- Rádiónál az **állomás neve az `album`**, az éppen szóló szám a `title`.
- Minden szám szövegként jön (`"volume":"7"`).
- A fájlt a moOde kb. 3 mp-enként frissíti, ezért a távvezérlő két lekérdezés között maga lépteti az időt.

## Borító URL

Két formában jön:

| Forma | Példa | Teendő |
|---|---|---|
| `/`-rel kezdődik | `/coverart.php/OSDISK%2FStereo%20Test%2F…` | változatlanul a cím elé |
| nincs `/` az elején | `imagesw%2Fradio-logos%2F…jpg` | `%2F` → `/`, elé `/` (a `%20` marad) |

A rádiólogók 300×300-as JPEG-ek. A helyi számok borítója a fájlba ágyazott kép (lehet nagy vagy PNG).
A moOde alapértelmezett borítója PNG – ezt a v0.2 még nem jeleníti meg.

## moode.local

A Mosaico a `.local` nevet mDNS-sel oldja fel (`mdns_query_a`). Ha a moOde nem válaszol három lekérdezésre,
újra feloldja – így ha DHCP-vel új IP-t kap, a távvezérlő megtalálja.
