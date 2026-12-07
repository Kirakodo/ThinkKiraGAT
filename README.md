# ThinkKiraGAT v0.8.2

Eigene Firmware für das **GAT562 30S T9 Mesh-Handheld** (GAT-IoT, auch als Meshnology verkauft): LoRa-Funkgerät mit T9-Tastatur, 1,3"-OLED, GPS und 1 W Sendeleistung.

> **Stand: v0.8.2 (7.12.2026).** Knotenliste aktualisiert sich auch ohne GPS-Uhrzeit, Update per USB sicherer. Neu: Seite „Karte & Wegpunkte“ wie bei ThinkKiraM5, Routen abfahren und Tracks aufzeichnen am Gerät (Aufzeichnung auch von der Webseite startbar). Ältere Firmware wird auf der Seite klar erkannt. Eigene Kira-Oberfläche mit Nachrichten, Knoten, Navigation, SOS und Wecker. Bedienung und Aussehen wie ThinkKiraSX, Funktionen wie ThinkKiraM5 (ohne WLAN). Meshtastic läuft nur noch als Funk-Unterbau.

## Funktionen

- **Funk:** Kira-Funk (wie ThinkKiraM5 und ThinkKiraSX) oder Meshtastic, umschaltbar unter Status → Funk. Vorgabe: Kira-Funk
- **Seiten:** Start, Nachrichten, Knoten, Navi, Status. Reihenfolge, Startseite und Statuszeile im Designer einstellbar
- **Nachrichten:** lesen, Schnellantworten, eigene Texte mit T9
- **Knoten:** Liste mit Entfernung und Empfang, Knoten öffnen und hinführen
- **Navi:** Pfeil, Entfernung, Ankunftston. Wegpunkte speichern und löschen, Richtung aus GPS
- **Routen:** bis 12 Routen mit je 40 Punkten (auf der Webseite geplant), Punkt für Punkt in Luftlinie, am Punkt automatisch weiter
- **Track:** Weg aufzeichnen (alle 10 s, ab 10 m), bis 5 Tracks mit je 1535 Punkten im Kartenspeicher
- **Karte:** Offline-Karte aus OpenStreetMap wie bei ThinkKiraM5 (zoomen, verschieben, mitlaufen, Norden oben oder Laufrichtung, Wegpunkt oder Ziel in Kartenmitte). Laden im Konfigurator, Platz für Karten ca. 890 KB im Gerät
- **SOS:** Taste lang drücken (Vorgabe #, einstellbar), 5 s Countdown, dann alle 30 s mit Position. SOS anderer Geräte (auch ThinkKiraM5) mit Alarm und „Hinführen“
- **Wecker, Energieprofile** (Automatisch, Wandern, Basis, Nur Nachrichten, Maximal sparen), **blaue LED** bei Nachricht, SOS und Wecker
- **Sprache:** Deutsch oder Englisch (am Gerät oder im Loader)
- **Update:** per USB ohne Knopf oder per Bluetooth

## Bedienung

| Taste | Wirkung |
|---|---|
| rechts / links | nächste / vorige Seite |
| hoch / runter | Eintrag wählen |
| Mitte | Start: Ping senden · Nachrichten: Antwort wählen · Knoten: öffnen · Navi: Ziel, Wegpunkte, Route, Track · Status: Einstellungen |
| DEL | zurück (beim Schreiben: Zeichen löschen) |
| 1–6 | direkt zur 1. bis 6. Seite |
| Karte: hoch / runter | zoomen (Mitte = Kartenmenü, beim Verschieben bewegen die Pfeile die Karte) |
| # lang | SOS (Taste einstellbar) |
| Schreiben | T9 wie am alten Handy, * = abc/Abc/ABC/123, Taste lang = Ziffer, Mitte = senden |

## Versionen

| Version | Inhalt |
|---|---|
| 0.1.x | Meshtastic-Grundlage, T9-Tastatur, Loader, Update per USB und Bluetooth |
| 0.2.x | Eigene Kira-Oberfläche, Nachrichten mit T9, Knotenliste, Kira-Funk |
| 0.3.x | GPS, Navigation, Wegpunkte |
| 0.4.x | SOS, Wecker, LED, Energieprofile |
| 0.5.x | Einstellungen per USB und Bluetooth (Konfigurator „ThinkKira“) |
| 0.6.x | Design wie ThinkKiraSX, neuer Designer, eigener Bildschirm-Treiber |
| 0.7.x | Offline-Karte wie ThinkKiraM5, Energieprofil „Automatisch“ |
| 0.8.x | Seite „Karte & Wegpunkte“, Routen, Tracks |

![Tastenbelegung](images/tasten.png)

## Aufspielen

**Ohne Knopf (empfohlen):** https://devsven.de/Key/ThinkKiraGAT öffnen, Gerät per USB-C an den PC, im Loader „Gerät verbinden und Firmware aufspielen“ klicken (Chrome/Edge). Das Gerät springt selbst in den Update-Modus.

**Über das Laufwerk (auch zum Komplett-Löschen):**

1. Antenne dran, Gerät per USB-C an den PC.
2. Laufwerk öffnen: im Konfigurator „Update-Modus“ klicken. Einen Reset-Knopf zum Drücken gibt es außen nicht.
3. Vorher sichern: `CURRENT.UF2` vom Laufwerk kopieren (Original-Firmware).
4. `thinkkira-gat.uf2` aus dem Release aufs Laufwerk ziehen. Das Gerät startet neu.

Per Bluetooth: App „nRF Device Firmware Update“, `thinkkira-gat-ota.zip` wählen.

Das Gerät hat kein WLAN, daher kein Update per WLAN.

## Konfigurator

Alle Einstellungen im Browser ändern (Chrome/Edge), per USB oder Bluetooth.

- **ThinkKira:** Funk, Sprache, Anzeige, Töne, LED, Energie, SOS, Wecker, Schnellantworten, Offline-Karte
- **Meshtastic-Unterbau:** Name, Kanäle, Funk, GPS, Energie, Module, Sicherung

## Karte & Wegpunkte

Wie bei ThinkKiraM5, per USB oder Bluetooth: Karte mit Ortssuche, Wegpunkte setzen, Routen planen, Tracks vom Gerät holen und als GPX speichern, eigene Offline-Karte bauen und aufs Gerät laden.

## Designer

Kira-Oberfläche wie bei ThinkKiraSX gestalten: Seiten-Reihenfolge, Seiten an/aus, Startseite, Statuszeile, Schnellantworten. Mit Vorschau, ohne Gerät nutzbar. Per USB oder Bluetooth aufs Gerät übertragen.

## Lizenz

GPL-3.0. Basiert auf [Meshtastic](https://github.com/meshtastic/firmware).
