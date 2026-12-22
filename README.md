# ThinkKiraGAT v0.9.12

Eigene Firmware für das **GAT562 30S T9 Mesh-Handheld** (GAT-IoT, auch als Meshnology verkauft): LoRa-Funkgerät mit T9-Tastatur, 1,3"-OLED, GPS und 1 W Sendeleistung.

> **Stand: v0.9.12 (22.12.2026).** Neu: Name und alle anderen Eingaben im Konfigurator bleiben gespeichert (vorher kam manchmal der alte Wert zurück), zu lange Texte werden schon beim Tippen begrenzt. 0.9.11: Werte in der Einstellungs-Liste passen jetzt zu den Seiten (Knoten ohne das eigene Gerät, Akku, Module, Nachrichten). 0.9.10: Im ThinkKira-Programm sind die Einstellungen jetzt eine Liste mit Suche, Gruppen, aktuellen Werten und Schaltern. Kira-Werte sind sofort nach dem Verbinden da. 0.9.9: Im ThinkKira-Programm mit mehreren verbundenen Geräten „Für alle übernehmen“ (Einstellungen, Kanäle, Design an mehrere Geräte). 0.9.8: „Gerät suchen“ aus dem ThinkKira-Programm (lauter Ton + LED, Taste = aus), Werkzeuge im Programm im App-Stil. 0.9.7: Im ThinkKira-Programm verbinden sich Konfigurator, Designer und Karte von selbst über das dort verbundene Gerät. 0.9.6: Eigenständig: keine Verweise mehr auf andere Projekte. 0.9.5: Wetter-Seite: kürzerer Hinweis ohne Daten. 0.9.4: Designer verbindet wieder per USB/Bluetooth. 0.9.3: Neue Seite „Wetter“ (WeatherNow): Temperatur, Wind, Tageswerte und Regen der nächsten 2 Stunden für die eigene GPS-Position. Kommt per Funk von einem anderen Gerät oder über den Konfigurator (Seite „Wetter“). 0.9.2: Knotenliste: alte Knoten verschwinden von selbst (einstellbar), „Knoten suchen“ und „Liste leeren“ am Gerät. 0.9.1: Tracks werden wieder aufgezeichnet (im internen Speicher, bleiben bei Updates erhalten). Kartenseite am Gerät zeigt Position, Wegpunkte, Ziel und laufenden Track (ohne Kartenhintergrund: das GAT562 hat keinen Kartenspeicher-Chip). Firmware und Konfigurator aufgeräumt. Eigene Kira-Oberfläche mit Nachrichten, Knoten, Navigation, SOS und Wecker. Meshtastic läuft nur noch als Funk-Unterbau.

## Funktionen

- **Funk:** Kira-Funk oder Meshtastic, umschaltbar unter Status → Funk. Vorgabe: Kira-Funk
- **Seiten:** Start, Nachrichten, Knoten, Navi, Status. Reihenfolge, Startseite und Statuszeile im Designer einstellbar
- **Nachrichten:** lesen, Schnellantworten, eigene Texte mit T9
- **Knoten:** Liste mit Entfernung und Empfang, Knoten öffnen und hinführen. Letzte Zeile „Suchen / Liste leeren“: Knoten in Reichweite abfragen, Liste leeren, alte Knoten ausblenden nach 1 h bis 7 Tagen (Standard 24 h)
- **Navi:** Pfeil, Entfernung, Ankunftston. Wegpunkte speichern und löschen, Richtung aus GPS
- **Routen:** bis 12 Routen mit je 40 Punkten (auf der Webseite geplant), Punkt für Punkt in Luftlinie, am Punkt automatisch weiter
- **Track:** Weg aufzeichnen (alle 10 s, ab 10 m), bis 5 Tracks mit je 1535 Punkten im internen Speicher
- **Karte:** eigene Position, Wegpunkte, Ziel und laufender Track zum Zoomen und Verschieben (keine Offline-Karte, kein Speicher-Chip)
- **SOS:** Taste lang drücken (Vorgabe #, einstellbar), 5 s Countdown, dann alle 30 s mit Position. SOS anderer Geräte mit Alarm und „Hinführen“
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
| 0.6.x | Neues Design, neuer Designer, eigener Bildschirm-Treiber |
| 0.7.x | Offline-Karte, Energieprofil „Automatisch“ |
| 0.8.x | Seite „Karte & Wegpunkte“, Routen, Tracks |
| 0.9.x | Update nur über den Loader, Tracks im internen Speicher, Aufräumen (keine Offline-Karte: kein Chip) |

![Tastenbelegung](images/tasten.png)

## Aufspielen

**Ohne Knopf (empfohlen):** https://devsven.de/Key/ThinkKiraGAT öffnen, Gerät per USB-C an den PC, im Loader „Gerät verbinden und Firmware aufspielen“ klicken (Chrome/Edge). Das Gerät springt selbst in den Update-Modus.

**Über das Laufwerk (auch zum Komplett-Löschen):**

1. Antenne dran, Gerät per USB-C an den PC.
2. Im Loader eine `.uf2`-Datei wählen (oder „komplett löschen“ anhaken). Der Loader öffnet das Laufwerk selbst. Einen Reset-Knopf gibt es außen nicht.
3. Vorher sichern: `CURRENT.UF2` vom Laufwerk kopieren (Original-Firmware).
4. `thinkkira-gat.uf2` aus dem Release aufs Laufwerk ziehen. Das Gerät startet neu.

Per Bluetooth: App „nRF Device Firmware Update“, `thinkkira-gat-ota.zip` wählen.

Das Gerät hat kein WLAN, daher kein Update per WLAN.

## Konfigurator

Alle Einstellungen im Browser ändern (Chrome/Edge), per USB oder Bluetooth.

- **ThinkKira:** Funk, Sprache, Anzeige, Töne, LED, Energie, SOS, Wecker, Schnellantworten
- **Meshtastic-Unterbau:** Name, Kanäle, Funk, GPS, Energie, Module, Sicherung

## Karte & Wegpunkte

Per USB oder Bluetooth: Karte mit Ortssuche, Wegpunkte setzen, Routen planen, Tracks vom Gerät holen und als GPX speichern.

## Designer

Kira-Oberfläche gestalten: Seiten-Reihenfolge, Seiten an/aus, Startseite, Statuszeile, Schnellantworten. Mit Vorschau, ohne Gerät nutzbar. Per USB oder Bluetooth aufs Gerät übertragen.

## Lizenz

GPL-3.0. Basiert auf [Meshtastic](https://github.com/meshtastic/firmware).
