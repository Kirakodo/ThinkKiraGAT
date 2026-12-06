# ThinkKiraGAT v0.1.0 (in Arbeit)

Eigene Firmware für das **GAT562 30S T9 Mesh-Handheld** (GAT-IoT, auch als Meshnology verkauft), ein LoRa-Funkgerät mit T9-Tastatur.

> **Stand: 0.1.0 in Arbeit, noch kein Release.** Erste Firmware baut auf Meshtastic auf (wie ThinkKira M5), mit eigener Variante fürs GAT562 und T9-Tastatur. Pins sind noch am echten Gerät zu prüfen.

Versionen: `0.<Phase>.<Fix>`. 1.0.0 kommt, wenn alles stabil läuft.

## Gerät

| Teil | Wert |
|---|---|
| MCU | Nordic nRF52840 (BLE 5, 1 MB Flash, 256 KB RAM), RAK4631-kompatibel |
| Funk | Semtech SX1262, bis 30 dBm (1 W), EU868 oder US915 |
| Display | 1,3" OLED 128×64, I²C |
| Tastatur | T9 (12 Tasten), Steuerkreuz, OK, Funktionstasten |
| GPS | Quectel L76K |
| Sensor | BMP280 (Temperatur, Luftdruck) |
| Akku | 2500 mAh, USB-C |
| Sonstiges | Buzzer, Laser, LEDs |
| WLAN | **keins** |

Weil das Gerät kein WLAN hat, gibt es **kein Update per WLAN**. Updates laufen per USB (UF2) oder Bluetooth (BLE-OTA).

## Funktionen (geplant)

Noch ist nichts davon fertig. Die Bilder sind Entwürfe, wie die Seiten auf dem 128×64-Display aussehen sollen.

### Bedienung

![Tastenbelegung](images/tasten.png)

- **Steuerkreuz:** zwischen Seiten wechseln, in Listen blättern, Cursor bewegen.
- **OK:** auswählen, Nachricht senden.
- **Menü / Zurück:** Menü öffnen, eine Ebene zurück.
- **DEL:** letztes Zeichen löschen.
- **T9-Tasten:** Text tippen wie am alten Handy (mehrfach drücken), `*` Groß/klein, `#` Zahlen. Außerhalb von Textfeldern als Schnellwahl.

### Startseite

![Startseite](images/display-start.png)

Uhrzeit, Akku, Funkband, Anzahl Knoten, neue Nachrichten und GPS-Empfang auf einen Blick.

### Nachrichten mit T9

![Nachricht schreiben](images/display-nachricht.png)

Nachrichten direkt am Gerät schreiben, ohne Handy. An einen Knoten oder an alle. Die untere Zeile zeigt, welche Buchstaben auf der gedrückten Taste liegen. Schnellantworten liegen auf den Zifferntasten.

### Knotenliste

![Knotenliste](images/display-knoten.png)

Alle Geräte in Funkreichweite mit Entfernung, Richtung, Signal (RSSI/SNR) und wann sie zuletzt gehört wurden.

### Navigation

![Navigation](images/display-kompass.png)

Pfeil zum Ziel mit Entfernung und Richtung. Ziel kann ein Knoten oder ein gespeicherter Wegpunkt sein. Position kommt vom eingebauten GPS (L76K).

### SOS

![SOS](images/display-sos.png)

Notruf mit Position an alle Geräte im Funknetz, wiederholt alle 30 s, bis er beendet wird. Empfängt ein ThinkKira ein SOS, bietet es an, dorthin zu navigieren.

### Weiteres

- **Energie:** Display-Abschaltung, GPS ein/aus, Sparprofile. Ziel: mehrere Tage Laufzeit.
- **Sensor:** Temperatur und Luftdruck vom BMP280.
- **Buzzer und LEDs:** Signal bei neuer Nachricht oder SOS.
- **Bluetooth:** Einstellungen per Handy, Update per BLE-OTA.

### Phasen

| Version | Inhalt |
|---|---|
| 0.1.x | Build über GitHub, Display, T9-Tastatur, LoRa senden/empfangen, Update per UF2 und BLE |
| 0.2.x | Nachrichten mit T9, Knotenliste |
| 0.3.x | GPS, Navigation, Wegpunkte |
| 0.4.x | SOS, Buzzer, LEDs, Energie sparen |
| 0.5.x | Einstellungen per Bluetooth |

Die Reihenfolge kann sich noch ändern.

## Flashen

**Vorher: Original-Firmware sichern**
1. Antenne anschrauben (nie ohne Antenne senden).
2. Gerät per USB-C an den PC.
3. Reset-Knopf im kleinen Loch neben USB-C **2× schnell drücken**. Ein Laufwerk erscheint.
4. `CURRENT.UF2` vom Laufwerk auf den PC kopieren. Das ist die Sicherung.
5. `INFO_UF2.TXT` öffnen und die Bootloader-Version notieren.

**Per USB (UF2)**
1. 2× Reset drücken, Laufwerk erscheint.
2. `thinkkira-gat.uf2` aus dem Release auf das Laufwerk ziehen (oder im Loader auf der KeyLink-Seite „Laufwerk wählen“).
3. Gerät startet von selbst neu.

Zurück zum Original: genauso, nur mit der gesicherten `CURRENT.UF2`.

**Per Bluetooth (BLE-OTA)**
1. App „nRF Device Firmware Update“ (Nordic) oder „MTools BLE“ öffnen.
2. Gerät wählen, `thinkkira-gat-ota.zip` aus dem Release auswählen, starten.

**Komplett löschen** (nur wenn nötig): zuerst `thinkkira-gat-erase.uf2` aufs Laufwerk, danach wieder 2× Reset und die Firmware.

## Designer

Oberfläche fürs 128×64-Display ohne Gerät entwerfen: Seiten an/aus und Reihenfolge, Bausteine der Startseite, Schnellantworten (Tasten 1–9). Ergebnis als Design-Datei `thinkkira-gat-design.json`. Übertragen aufs Gerät kommt mit einer späteren Version.

## Lizenz

GPL-3.0. Basiert auf [Meshtastic](https://github.com/meshtastic/firmware).
