# Ütemterv

## Kész

**v0.1**
- Lejátszó: cím, előadó, rádió, pozíció- és hangerőgyűrű
- Lejátszás/szünet, stop (hosszú nyomás), előző, következő, némítás
- Tekerés és hangerő húzással, rezgéssel
- Wi-Fi-lista és billentyűzet a készüléken, moOde-cím (`moode.local` / kézi)
- Automatikus Wi-Fi-beállítás, ha a hálózat nem érhető el
- Induló képernyő a logóval, magyar ékezetes betűk

**v0.2**
- Borítókép középen, elmosott háttér
- Lefordításra szünet, visszafordításra folytatás
- Javítva: folyamatosan járó rezgőmotor

**v0.2.1**
- Javítva: a moOde HTML-kódolt karakterei (pl. „Sweat &amp;amp; Tears” → „Sweat & Tears”)

## Tervben

- [ ] Kijelző-sötétítés és alvás (a 65 mAh akku miatt), ébresztés felemelésre (IMU)
- [ ] Gyorsabb képernyőfrissítés (a teljes képkocka most kb. 0,2 mp)
- [ ] PNG-borító
- [ ] Magyar QWERTZ billentyűzet
- [ ] Több moOde-lejátszó felderítése a hálózaton (mDNS)
- [ ] `get_volume` használata: a hangerőgyűrű tiltása, ha a forrás nem vezérelhető (pl. AirPlay, Bluetooth)
- [ ] Function gomb: némítás
- [ ] Interaction modul: LED-es hangerőcsík, érintőpadok Vol−/Vol+ gombnak
- [ ] Lejátszási sor / rádióállomás-lista
