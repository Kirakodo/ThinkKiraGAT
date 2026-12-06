# ThinkKiraGAT v0.1.4

Eigene Firmware für das **GAT562 30S T9 Mesh-Handheld** (GAT-IoT, auch als Meshnology verkauft): LoRa-Funkgerät mit T9-Tastatur, 1,3"-OLED, GPS und 1 W Sendeleistung.

> **Stand: v0.1.4.** Erste Version auf Basis von Meshtastic, mit eigener Geräte-Variante und T9-Tastatur. Pins werden noch am Gerät geprüft.

## Was geht

- Nachrichten senden und empfangen über LoRa (Meshtastic-kompatibel, EU868)
- T9-Tastatur: tippen wie am alten Handy, DEL löscht, Steuerkreuz zum Blättern
- GPS (L76K), Akkuanzeige, Buzzer
- Update per USB (UF2) oder Bluetooth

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

Alle Einstellungen im Browser ändern (Chrome/Edge), per USB oder Bluetooth: Name, Kanäle, Funk, GPS, Energie, Anzeige, Module, Schnellantworten, Sicherung.

## Designer

Seiten, Startseite und Schnellantworten fürs 128×64-Display entwerfen, ohne Gerät. Übertragen aufs Gerät kommt später.

## Lizenz

GPL-3.0. Basiert auf [Meshtastic](https://github.com/meshtastic/firmware).
