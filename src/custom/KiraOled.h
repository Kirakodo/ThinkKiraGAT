// ThinkKira GAT – eigener OLED-Treiber (SSD1306 wie die Original-GAT562-Firmware, SH1106 als Ausweichweg)
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <OLEDDisplay.h>
#include <Wire.h>

namespace ThinkKira
{
// Schreibt immer das ganze Bild (keine Teil-Updates, die bei Störungen Reste stehen lassen),
// setzt den Controller regelmäßig neu auf (Spannungseinbrüche beim Senden mit 1 W) und nach I²C-Fehlern.
class KiraOled : public OLEDDisplay
{
  public:
    KiraOled(uint8_t address, bool sh1106) : addr(address), sh(sh1106) { setGeometry(GEOMETRY_128_64); }

    void setFlip(bool f) { flip = f; }
    void setLevel(uint8_t c) { contrast = c; }
    void forceInit() { needInit = true; }

    void display() override
    {
        uint32_t now = millis();
        if (needInit || now - lastInit > 30000) {
            setup(false);
            needInit = false;
            lastInit = now;
        }
        bool ok = true;
        if (sh) {
            for (uint8_t p = 0; p < 8; p++) {
                cmd(0xB0 + p);
                cmd(0x02); // SH1106: sichtbare Spalten 2..129
                cmd(0x10);
                ok &= data(buffer + p * 128, 128);
            }
        } else {
            cmd(0x21); // Spalten 0..127
            cmd(0);
            cmd(127);
            cmd(0x22); // Seiten 0..7
            cmd(0);
            cmd(7);
            ok &= data(buffer, 1024);
        }
        if (!ok || i2cErr)
            needInit = true;
        i2cErr = false;
    }

  protected:
    int getBufferOffset() override { return 0; }
    bool connect() override { return true; } // Wire läuft schon (Meshtastic)
    void sendInitCommands() override { setup(true); }
    void sendCommand(uint8_t c) override { cmd(c); }

  private:
    uint8_t addr;
    bool sh;
    bool flip = false;
    bool needInit = false;
    bool i2cErr = false;
    uint8_t contrast = 0xCF;
    uint32_t lastInit = 0;

    void cmd(uint8_t c)
    {
        Wire.beginTransmission(addr);
        Wire.write(0x80);
        Wire.write(c);
        if (Wire.endTransmission() != 0)
            i2cErr = true;
    }
    bool data(const uint8_t *p, uint16_t n)
    {
        bool ok = true;
        while (n) {
            uint8_t len = n > 16 ? 16 : n;
            Wire.beginTransmission(addr);
            Wire.write(0x40);
            Wire.write(p, len);
            if (Wire.endTransmission() != 0)
                ok = false;
            p += len;
            n -= len;
        }
        return ok;
    }
    // full = beim Start (mit Aus/An); sonst nur Einstellungen auffrischen, ohne Flackern
    void setup(bool full)
    {
        if (full)
            cmd(0xAE); // aus
        cmd(0xD5);     // Takt
        cmd(0x80);
        cmd(0xA8); // 64 Zeilen
        cmd(0x3F);
        cmd(0xD3); // kein Versatz
        cmd(0x00);
        cmd(0x40); // Startzeile 0
        if (sh) {
            cmd(0xAD); // Ladungspumpe an
            cmd(0x8B);
        } else {
            cmd(0x8D); // Ladungspumpe an
            cmd(0x14);
            cmd(0x20); // horizontale Adressierung
            cmd(0x00);
        }
        cmd(flip ? 0xA1 : 0xA0); // Spalten
        cmd(flip ? 0xC8 : 0xC0); // Zeilen
        cmd(0xDA);
        cmd(0x12);
        cmd(0x81); // Kontrast
        cmd(contrast);
        cmd(0xD9);
        cmd(0xF1);
        cmd(0xDB);
        cmd(0x40);
        cmd(0xA4); // RAM anzeigen
        cmd(0xA6); // nicht invertiert
        if (!sh)
            cmd(0x2E); // kein Scrollen
        if (full || on)
            cmd(0xAF);
    }

  public:
    bool on = true;
    void powerOn()
    {
        on = true;
        needInit = true;
        cmd(0xAF);
    }
    void powerOff()
    {
        on = false;
        cmd(0xAE);
    }
};
} // namespace ThinkKira
