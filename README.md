# ThinkKiraGAT v0.9.23

Eigene Firmware für das **GAT562 30S T9 Mesh-Handheld** (GAT-IoT, auch als Meshnology verkauft): LoRa-Funkgerät mit T9-Tastatur, 1,3"-OLED, GPS und 1 W Sendeleistung.

> **Stand: v0.9.23 (28.12.2026).** Neu: Akku-Hinweis: Hängt das GAT 4 Stunden am Strom, meldet es „abstecken“. Ein- und ausschalten unter Status oder im Konfigurator. SOS-Countdown, Wiederholung und Kanal sind einstellbar wie bei M5 und SX, ebenso, wann die blaue LED blinkt. „Anzeige aus nach“ gibt es auch mit 2 und 10 Minuten. Beim Ausschalten geht die Anzeige jetzt immer aus (blieb vorher an und zog Strom). Gilt für Menü, App und leeren Akku. Der Konfigurator zeigt „Fester PIN“ nur, wenn der passende Bluetooth-Modus eingestellt ist. Konsole mit `help`, `info`, `status`, `update` und mehr, im ThinkKira-Programm und in der App unter Gerät → Konsole, am USB-Kabel mit `help`. Eigene Kira-Oberfläche mit Nachrichten, Knoten, Navigation, Wetter, SOS und Wecker. Meshtastic läuft nur noch als Funk-Unterbau. Ältere Versionen: [Versionen](#versionen).

## Inhalt

[Funktionen](#funktionen) · [Bedienung](#bedienung) · [Aufspielen](#aufspielen) · [ThinkKira-Programm](#thinkkira-programm-pc-und-android) · [Konfigurator](#konfigurator) · [Karte](#karte--wegpunkte) · [Designer](#designer) · [Versionen](#versionen)

## Funktionen

- **Funk:** Kira-Funk oder Meshtastic, umschaltbar unter Status → Funk. Vorgabe: Kira-Funk
- **Seiten:** Start, Nachrichten, Knoten, Navi, Status, Karte, Wetter. Reihenfolge, Startseite und Statuszeile im Designer einstellbar
- **Nachrichten:** lesen, Schnellantworten, eigene Texte mit T9
- **Knoten:** Liste mit Entfernung und Empfang, Knoten öffnen und hinführen. Letzte Zeile „Suchen / Liste leeren“: Knoten in Reichweite abfragen, Liste leeren, alte Knoten ausblenden nach 1 h bis 7 Tagen (Standard 24 h)
- **Navi:** Pfeil, Entfernung, Ankunftston. Wegpunkte speichern und löschen, Richtung aus GPS
- **Routen:** bis 12 Routen mit je 40 Punkten (auf der Webseite geplant), Punkt für Punkt in Luftlinie, am Punkt automatisch weiter
- **Track:** Weg aufzeichnen (alle 10 s, ab 10 m), bis 5 Tracks mit je 1535 Punkten im internen Speicher
- **Karte:** eigene Position, Wegpunkte, Ziel und laufender Track zum Zoomen und Verschieben (keine Offline-Karte, kein Speicher-Chip)
- **Wetter** (WeatherNow): Temperatur, Wind, Tageswerte und Regen der nächsten 2 Stunden für die eigene Position. Kommt per Funk von einem anderen Gerät oder über den Konfigurator. Ohne GPS: dort einen Ort eintragen
- **Live-Standort:** Webhook-Adresse, Name und Abstand stehen im Gerät (Gerät → GPS). Gesendet wird über das ThinkKira-Programm oder die App, solange das Gerät verbunden ist. Bleibt auch nach einem Neustart an, bis du ihn ausschaltest. Nach dem Einschalten meldet er sich einmal auch ohne Position.
- **MQTT:** eigener oder öffentlicher Server, im Konfigurator einzeln wählbar, was gesendet (Standort, Akku, Name, Nachrichten, Daten anderer Geräte) und was geholt wird (Uhrzeit, Nachrichten, Standorte), je Kanal an oder aus. Läuft über das ThinkKira-Programm oder die App, solange das Gerät dort per USB oder Bluetooth verbunden ist.
- **SOS:** Taste lang drücken (Vorgabe #, einstellbar), Countdown (Vorgabe 5 s), dann mit Position wiederholt (Vorgabe alle 30 s). Countdown, Abstand und Kanal einstellbar. SOS anderer Geräte mit Alarm und „Hinführen“
- **Wecker, Energieprofile** (Automatisch, Wandern, Basis, Nur Nachrichten, Maximal sparen), **blaue LED** bei Wecker und wählbar bei Nachricht, SOS, Ziel erreicht, GPS-Position, Track und schwachem Akku
- **Akku-Hinweis:** nach 4 Stunden am Strom, an oder aus. Den Akkustand kann das GAT am Kabel nicht messen, darum zählt die Zeit
- **Konsole:** `help` zeigt alle Befehle des Geräts, dazu `info`, `status`, `version`, `update`, `neustart`, `nodes`, `funk`, `suchen`, `live`, `mqtt`, `modus`, `sprache`, `gps`, `wetter`, `track`. Im ThinkKira-Programm und in der App unter **Gerät** → **Konsole**, am USB-Kabel (115200 Baud) mit `help`. `update` nennt die Version, aufgespielt wird im Programm oder in der App unter **Firmware**
- **Sprache:** Deutsch oder Englisch (am Gerät oder im Loader)
- **Update:** per USB ohne Knopf oder per Bluetooth, auch aus dem ThinkKira-Programm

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

## ThinkKira-Programm (PC und Android)

Ein Programm für alle ThinkKira-Geräte: [ThinkKira](https://github.com/Kirakodo/ThinkKira#download) für Windows und Android.

- Verbindet sich einmal mit dem GAT (Bluetooth oder am PC USB) und merkt es sich. Konfigurator, Designer und Karte nutzen diese Verbindung.
- **Einstellungen** als Liste mit Suche, Gruppen und aktuellen Werten. **Für alle übernehmen** schickt Einstellungen, Kanäle oder ein Design an mehrere Geräte.
- **Orten:** Gerät auf der Karte, Entfernung und Richtung, **Piepen** (lauter Ton und LED).
- **Firmware:** am PC per USB, in der Android-App per Bluetooth.

## Konfigurator

Alle Einstellungen im Browser ändern (Chrome/Edge), per USB oder Bluetooth.

- **ThinkKira:** Funk, Sprache, Anzeige, Töne, LED, Energie, SOS, Wecker, Schnellantworten
- **Meshtastic-Unterbau:** Name, Kanäle, Funk, GPS, fester Standort (ohne GPS), Energie, Module, Sicherung
- **Mesh-Nummer:** Unter „Sicherheit“ gibt „Neue Mesh-Nummer“ dem Gerät eine eigene, neue Nummer, falls zwei Geräte dieselbe haben. Eine Sicherung überträgt den Schlüssel nur auf das Gerät zurück, von dem sie stammt.

## Karte & Wegpunkte

Per USB oder Bluetooth: Karte mit Ortssuche, Wegpunkte setzen, Routen planen, Tracks vom Gerät holen und als GPX speichern.

## Designer

Kira-Oberfläche gestalten: Seiten-Reihenfolge, Seiten an/aus, Startseite, Statuszeile, Schnellantworten. Mit Vorschau, ohne Gerät nutzbar. Per USB oder Bluetooth aufs Gerät übertragen.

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
| 0.9.0–0.9.1 | Update nur über den Loader, Tracks im internen Speicher, Aufräumen (keine Offline-Karte: kein Chip) |
| 0.9.2 | Alte Knoten verschwinden von selbst, „Knoten suchen“ und „Liste leeren“ |
| 0.9.3–0.9.5 | Seite „Wetter“, Designer verbindet wieder per USB und Bluetooth |
| 0.9.6 | Eigenständig, keine Verweise mehr auf andere Projekte |
| 0.9.7 | Werkzeuge nutzen die zentrale Verbindung des ThinkKira-Programms |
| 0.9.8 | „Gerät suchen“ (Ton und LED, Taste = aus), Werkzeuge im App-Stil |
| 0.9.9 | „Für alle übernehmen“ bei mehreren Geräten |
| 0.9.10 | Einstellungen im ThinkKira-Programm als Liste mit Suche, Gruppen, Werten und Schaltern |
| 0.9.11 | Werte in der Einstellungs-Liste passen zu den Seiten (Knoten, Akku, Module, Nachrichten) |
| 0.9.12 | Eingaben im Konfigurator bleiben gespeichert |
| 0.9.13 | Konfigurator zeigt nur noch, was das GAT562 kann, Schalter für Geräte-Telemetrie |
| 0.9.14 | Knopf „Neue Mesh-Nummer“ (Sicherheit), Sicherungen kopieren den Schlüssel nicht mehr auf ein anderes Gerät |
| 0.9.15 | Wetter lässt sich ohne GPS speichern (Ort eintragen) und im ThinkKira-Programm abrufen, neue Box „Fester Standort“ im Konfigurator |
| 0.9.16 | Live-Standort: Adresse, Name und Abstand im Gerät gespeichert (Gerät → GPS), gilt für PC und Handy, kein doppeltes Senden. MQTT über das ThinkKira-Programm oder die App: Server, Senden, Holen und Kanäle einzeln wählbar |
| 0.9.17 | Behoben: Die Seite GPS lässt sich auch mit einem ThinkKira-Programm vor 0.1.72 wieder öffnen |
| 0.9.18 | Live-Standort bleibt auch nach einem Neustart an, bis du ihn ausschaltest. Meldet sich beim Einschalten einmal bei der Live-Seite, auch ohne Position. Behoben: Die Geräte-Info im Konfigurator zeigt die ThinkKira-Version statt der Meshtastic-Nummer, der Loader beim Auslesen ebenso |
| 0.9.19 | Konsole: `help` zeigt alle Befehle des Geräts, dazu `info`, `status`, `version`, `update`, `neustart`, `nodes`, `funk`, `suchen` und mehr, gleich über USB, Bluetooth |
| 0.9.21 | Beim Ausschalten geht die Anzeige jetzt immer aus (blieb vorher an und zog Strom). Gilt für Menü, App und leeren Akku. |
| 0.9.22 | SOS: Countdown, Wiederholung und Kanal einstellbar. Blaue LED: wählbar, wann sie blinkt. „Anzeige aus nach“ auch 2 und 10 Minuten. Alles auch im ThinkKira-Programm für alle Geräte zusammen |
| 0.9.23 | Akku-Hinweis: Hängt das GAT 4 Stunden am Strom, meldet es „abstecken“. Ein- und ausschalten unter Status oder im Konfigurator. |
| 0.9.20 | Der Konfigurator zeigt „Fester PIN“ nur, wenn der passende Bluetooth-Modus eingestellt ist. |

## Lizenz

GPL-3.0. Basiert auf [Meshtastic](https://github.com/meshtastic/firmware).
