# ThinkKiraGAT v0.1.0 (in Arbeit)

Eigene Firmware für das **GAT562 30S T9 Mesh-Handheld** (GAT-IoT, auch als Meshnology verkauft), ein LoRa-Funkgerät mit T9-Tastatur.

> **Stand: noch keine Firmware, noch kein Release.** Das Repo wird gerade aufgesetzt. Erste Version wird 0.1.0.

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

<img src="https://raw.githubusercontent.com/Kirakodo/ThinkKiraGAT/main/docs/bilder/tasten.png" width="420" alt="Tastenbelegung">

- **Steuerkreuz:** zwischen Seiten wechseln, in Listen blättern, Cursor bewegen.
- **OK:** auswählen, Nachricht senden.
- **Menü / Zurück:** Menü öffnen, eine Ebene zurück.
- **DEL:** letztes Zeichen löschen.
- **T9-Tasten:** Text tippen wie am alten Handy (mehrfach drücken), `*` Groß/klein, `#` Zahlen. Außerhalb von Textfeldern als Schnellwahl.

### Startseite

<img src="https://raw.githubusercontent.com/Kirakodo/ThinkKiraGAT/main/docs/bilder/display-start.png" width="420" alt="Startseite">

Uhrzeit, Akku, Funkband, Anzahl Knoten, neue Nachrichten und GPS-Empfang auf einen Blick.

### Nachrichten mit T9

<img src="https://raw.githubusercontent.com/Kirakodo/ThinkKiraGAT/main/docs/bilder/display-nachricht.png" width="420" alt="Nachricht schreiben">

Nachrichten direkt am Gerät schreiben, ohne Handy. An einen Knoten oder an alle. Die untere Zeile zeigt, welche Buchstaben auf der gedrückten Taste liegen. Schnellantworten liegen auf den Zifferntasten.

### Knotenliste

<img src="https://raw.githubusercontent.com/Kirakodo/ThinkKiraGAT/main/docs/bilder/display-knoten.png" width="420" alt="Knotenliste">

Alle Geräte in Funkreichweite mit Entfernung, Richtung, Signal (RSSI/SNR) und wann sie zuletzt gehört wurden.

### Navigation

<img src="https://raw.githubusercontent.com/Kirakodo/ThinkKiraGAT/main/docs/bilder/display-kompass.png" width="420" alt="Navigation">

Pfeil zum Ziel mit Entfernung und Richtung. Ziel kann ein Knoten oder ein gespeicherter Wegpunkt sein. Position kommt vom eingebauten GPS (L76K).

### SOS

<img src="https://raw.githubusercontent.com/Kirakodo/ThinkKiraGAT/main/docs/bilder/display-sos.png" width="420" alt="SOS">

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
2. `.uf2`-Datei auf das Laufwerk ziehen.
3. Gerät startet von selbst neu.

Zurück zum Original: genauso, nur mit der gesicherten `CURRENT.UF2`.

**Per Bluetooth (BLE-OTA)**
1. App „nRF Device Firmware Update“ (Nordic) oder „MTools BLE“ öffnen.
2. Gerät wählen, DFU-`.zip` auswählen, starten.

## Lizenz

Folgt mit der ersten Firmware.
