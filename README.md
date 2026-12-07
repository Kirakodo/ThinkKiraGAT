# ThinkKiraGAT v0.6.0

Eigene Firmware für das **GAT562 30S T9 Mesh-Handheld** (GAT-IoT, auch als Meshnology verkauft): LoRa-Funkgerät mit T9-Tastatur, 1,3"-OLED, GPS und 1 W Sendeleistung.

> **Stand: v0.6.0.** Eigene Kira-Oberfläche mit Navigation, SOS und Wecker (Bedienung und Aussehen wie ThinkKiraSX), Meshtastic nur noch als Funk-Unterbau.

## Was geht

- Kira-Funk (wie ThinkKiraM5 und ThinkKiraSX) oder Meshtastic, umschaltbar unter Status → Funk. Vorgabe: Kira-Funk
- Seiten Start, Nachrichten, Knoten, Navi, Status
- Navigation zu Wegpunkten und Knoten (Pfeil, Entfernung, Ankunftston), Wegpunkte speichern
- SOS: Taste lang drücken (Vorgabe #, einstellbar), 5 s Countdown, dann alle 30 s mit Position. SOS anderer Geräte (auch ThinkKiraM5) mit Alarm und „Hinführen“
- Energieprofile (Wandern, Basis, Nur Nachrichten, Maximal sparen), Wecker, blaue LED bei Nachricht/SOS/Wecker
- Nachrichten lesen, Schnellantworten, eigene Texte mit T9
- Deutsch oder Englisch (am Gerät oder im Loader)
- Update per USB (ohne Knopf) oder Bluetooth

## Bedienung

| Taste | Wirkung |
|---|---|
| rechts / links | nächste / vorige Seite |
| hoch / runter | Eintrag wählen |
| Mitte | Start: Ping senden · Nachrichten: Antwort wählen · Knoten: öffnen · Navi: Ziel und Wegpunkte · Status: Einstellungen |
| DEL | zurück (beim Schreiben: Zeichen löschen) |
| 1–5 | direkt zu Start, Nachrichten, Knoten, Navi, Status |
| Schreiben | T9 wie am alten Handy, * = abc/Abc/ABC/123, Taste lang = Ziffer, Mitte = senden |

## Geplant

| Version | Inhalt |
|---|---|
| 0.2.x | Nachrichten mit T9, Knotenliste |
| 0.3.x | GPS, Navigation, Wegpunkte |
| 0.4.x | SOS, Buzzer, LEDs, Energie sparen |
| 0.5.x | Einstellungen per Bluetooth |

![Tastenbelegung](images/tasten.png)

## Aufspielen

**Ohne Knopf (empfohlen):** Gerät per USB-C an den PC, im Loader „Gerät verbinden und Firmware aufspielen“ klicken (Chrome/Edge). Das Gerät springt selbst in den Update-Modus.

**Über das Laufwerk (auch zum Komplett-Löschen):**

1. Antenne dran, Gerät per USB-C an den PC.
2. Laufwerk öffnen: im Konfigurator „Update-Modus“ klicken. Einen Reset-Knopf zum Drücken gibt es außen nicht.
3. Vorher sichern: `CURRENT.UF2` vom Laufwerk kopieren (Original-Firmware).
4. `thinkkira-gat.uf2` aus dem Release aufs Laufwerk ziehen. Das Gerät startet neu.

Per Bluetooth: App „nRF Device Firmware Update“, `thinkkira-gat-ota.zip` wählen.

Das Gerät hat kein WLAN, daher kein Update per WLAN.

## Konfigurator

Alle Einstellungen im Browser ändern (Chrome/Edge), per USB oder Bluetooth. Bereich „ThinkKira“: Funk, Sprache, Anzeige, Töne, LED, Energie, SOS, Wecker, Schnellantworten. Dazu: Name, Kanäle, Funk, GPS, Energie, Anzeige, Module, Schnellantworten, Sicherung.

## Designer

Kira-Oberfläche wie bei ThinkKiraSX gestalten: Seiten-Reihenfolge, Seiten an/aus, Startseite, Statuszeile, Schnellantworten. Mit Vorschau, ohne Gerät nutzbar. Per USB oder Bluetooth aufs Gerät übertragen.

## Lizenz

GPL-3.0. Basiert auf [Meshtastic](https://github.com/meshtastic/firmware).
