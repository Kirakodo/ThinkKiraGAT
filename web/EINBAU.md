# Einbau in devsven.de (für die Website-Sitzung „DevSven Page“)

Ziel: `https://devsven.de/Key/ThinkKiraGAT` → Unterseite `SUBPAGES/keylink/ThinkKiraGAT`.
Tabs: **Beschreibung** (README) · **Loader** · **Designer**. Keine Tabs „Übersicht“ und „Konfigurator“ (beim GAT ohne Funktion).
Bootstrap 5 und Font Awesome kommen von der einbettenden Seite.

## Einmalig hochladen

| Datei | Wohin |
|---|---|
| `flash/firmware.php` | öffentlich: `/_scripts/php/keylink/thinkkiragat/firmware.php` |

Test: `https://devsven.de/_scripts/php/keylink/thinkkiragat/firmware.php?asset=manifest.json` liefert JSON mit der Version.
Braucht PHP mit cURL und ausgehendem HTTPS zu github.com.

## Loader (Karte `Loader.php`)

```html
<link rel="stylesheet" href="/_scripts/php/keylink/thinkkiragat/firmware.php?asset=thinkkira-gat-loader.css">
<div id="tk-gat-loader" data-firmware="/_scripts/php/keylink/thinkkiragat/firmware.php"></div>
<script type="module" src="/_scripts/php/keylink/thinkkiragat/firmware.php?asset=thinkkira-gat-loader.js"></script>
```

- Das GAT562 hat kein WLAN und keinen ESP32: Der Loader schreibt die UF2-Datei direkt aufs USB-Laufwerk des Geräts
  (nach 2× Reset), über die File-System-Access-API. Nur Chrome/Edge am PC, nur HTTPS.
- Andere Browser: Download-Knöpfe (UF2, Bluetooth-ZIP, Lösch-UF2), Datei selbst aufs Laufwerk ziehen.
- Option „Gerät vorher komplett löschen“ ist standardmäßig aus.

## Designer (Karte `Designer.php`)

```html
<div id="tk-gat-designer"></div>
<script type="module" src="/_scripts/php/keylink/thinkkiragat/firmware.php?asset=thinkkira-gat-designer.js"></script>
```

- Braucht kein Gerät. Entwurf bleibt im Browser, Export/Import als `thinkkira-gat-design.json`.

## Erlaubte Dateien in `firmware.php`
`?asset=` `manifest.json` · `thinkkira-gat.uf2` · `thinkkira-gat-ota.zip` · `thinkkira-gat-erase.uf2` ·
`thinkkira-gat-loader.js` · `thinkkira-gat-loader.css` · `thinkkira-gat-designer.js` · `thinkkira-gat-designer.html`
Dazu `?releases=1` (Versionsliste) und `?tag=v0.1.0&asset=…` (ältere Version), `&download=1` erzwingt Download.

## Updates
Alles kommt aus `https://github.com/Kirakodo/ThinkKiraGAT/releases/latest`. Neues Release = Seite aktuell.
Neu hochladen nur, wenn sich `firmware.php` ändert oder neue Dateinamen dazukommen.
