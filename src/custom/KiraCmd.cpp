// ThinkKiraGAT – Befehlskanal für den Konfigurator (USB oder Bluetooth), Port 287 wie bei ThinkKiraM5.
// Nur vom angeschlossenen Client (nicht über Funk). Antworten gehen als Text auf Port 287 zurück:
//   "kget"            -> "k|schluessel=wert" je Einstellung, dann "k|end|<version>"
//   "kset|schluessel=wert" -> "k|ok|schluessel" oder "err|…"; Funkmodus/Energie mit Bluetooth-Wechsel: Neustart
//   Offline-Karte wie ThinkKiraM5: mapb|bytes -> k|ready · mapd|offset|base64 -> k|a|bytes · mapq -> k|a|bytes|erwartet|läuft
//   · mape -> k|ok|bytes · mapx -> k|none · mapi -> k|info|bytes|stufe|latMin|lonMin|latMax|lonMax|speicher oder k|none|speicher
// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && !HAS_SCREEN
#include "KiraMap.h"
#include "KiraPower.h"
#include "KiraSettings.h"
#include "MeshService.h"
#include "NodeDB.h"
#include "main.h"
#include "mesh/SinglePortModule.h"
#include <stdlib.h>
#include <string.h>

#ifndef THINKKIRA_GAT_VERSION
#define THINKKIRA_GAT_VERSION "?"
#endif

namespace ThinkKira
{

class KiraCmdModule : public SinglePortModule
{
  public:
    KiraCmdModule() : SinglePortModule("thinkkira", (meshtastic_PortNum)287) {}

  protected:
    ProcessMessage handleReceived(const meshtastic_MeshPacket &mp) override
    {
        if (!isFromUs(&mp))
            return ProcessMessage::STOP; // nicht über Funk
        char cmd[240] = {0};
        size_t n = mp.decoded.payload.size < sizeof(cmd) - 1 ? mp.decoded.payload.size : sizeof(cmd) - 1;
        memcpy(cmd, mp.decoded.payload.bytes, n);
        if (!strcmp(cmd, "kget"))
            sendAll();
        else if (!strncmp(cmd, "kset|", 5))
            set(cmd + 5);
        else if (!strncmp(cmd, "map", 3))
            mapCommand(cmd);
        else
            reply("err|unbekannter Befehl");
        return ProcessMessage::STOP;
    }

  private:
    void mapCommand(const char *cmd)
    {
        KiraMapFile &m = mapFile();
        std::string err;
        char b[120];
        if (!strncmp(cmd, "mapd|", 5)) {
            // Stück mit falschem Offset (Wiederholung) verwerfen; der Konfigurator macht beim gemeldeten Stand weiter
            const char *data = strchr(cmd + 5, '|');
            uint32_t off = strtoul(cmd + 5, nullptr, 10);
            if (data && off == m.received() && !m.appendBase64(data + 1))
                return reply("err|Karte: Daten konnten nicht geschrieben werden");
            snprintf(b, sizeof(b), "k|a|%lu", (unsigned long)m.received());
            reply(b);
        } else if (!strcmp(cmd, "mapq")) {
            snprintf(b, sizeof(b), "k|a|%lu|%lu|%d", (unsigned long)m.received(), (unsigned long)m.expected(), m.isUploading() ? 1 : 0);
            reply(b);
        } else if (!strncmp(cmd, "mapb|", 5)) {
            if (m.beginUpload(strtoul(cmd + 5, nullptr, 10), err))
                reply("k|ready");
            else
                reply(("err|Karte: " + err).c_str());
        } else if (!strcmp(cmd, "mape")) {
            if ((!m.isUploading() && m.available() && m.fileSize() == m.expected()) || m.finishUpload(err)) {
                snprintf(b, sizeof(b), "k|ok|%lu", (unsigned long)m.fileSize());
                reply(b);
            } else
                reply(("err|Karte: " + err).c_str());
        } else if (!strcmp(cmd, "mapx")) {
            m.remove();
            snprintf(b, sizeof(b), "k|none|%lu", (unsigned long)m.storageBytes());
            reply(b);
        } else if (!strcmp(cmd, "mapi")) {
            if (!m.available()) {
                snprintf(b, sizeof(b), "k|none|%lu", (unsigned long)m.storageBytes());
                return reply(b);
            }
            const MapHeader &h = m.header();
            snprintf(b, sizeof(b), "k|info|%lu|%u|%ld|%ld|%ld|%ld|%lu", (unsigned long)m.fileSize(), (unsigned)h.level, (long)h.latMin,
                     (long)h.lonMin, (long)h.latMax, (long)h.lonMax, (unsigned long)m.storageBytes());
            reply(b);
        } else
            reply("err|unbekannter Befehl");
    }
    void reply(const char *text)
    {
        meshtastic_MeshPacket *p = allocDataPacket();
        if (!p)
            return;
        p->from = p->to = nodeDB->getNodeNum();
        size_t len = strlen(text);
        if (len > sizeof(p->decoded.payload.bytes))
            len = sizeof(p->decoded.payload.bytes);
        memcpy(p->decoded.payload.bytes, text, len);
        p->decoded.payload.size = len;
        service->sendToPhone(p);
    }
    void sendAll()
    {
        char t[640], line[240];
        settingsText(t, sizeof(t));
        for (char *s = t; *s;) {
            char *e = strchr(s, '\n');
            if (e)
                *e = 0;
            snprintf(line, sizeof(line), "k|%s", s);
            reply(line);
            if (!e)
                break;
            s = e + 1;
        }
        snprintf(line, sizeof(line), "k|end|%s", THINKKIRA_GAT_VERSION);
        reply(line);
    }
    void set(char *kv)
    {
        char *eq = strchr(kv, '=');
        if (!eq) {
            reply("err|Format: schluessel=wert");
            return;
        }
        *eq = 0;
        const char *key = kv, *val = eq + 1;
        char out[64];
        if (!strcmp(key, "profile")) {
            int p = atoi(val);
            if (p < 0 || p >= PROF_COUNT) {
                reply("err|Energieprofil ungültig");
                return;
            }
            bool reboot = applyProfile((uint8_t)p);
            snprintf(out, sizeof(out), "k|ok|%s", key);
            reply(out);
            if (reboot)
                rebootAtMsec = millis() + 2000;
            return;
        }
        RadioMode before = settings().radioMode;
        if (!setSetting(key, val)) {
            snprintf(out, sizeof(out), "err|unbekannte Einstellung %s", key);
            reply(out);
            return;
        }
        saveSettings();
        snprintf(out, sizeof(out), "k|ok|%s", key);
        reply(out);
        if (settings().radioMode != before) // neues Sync-Word gilt erst nach dem Neustart
            rebootAtMsec = millis() + 2000;
    }
};

void setupCmd()
{
    static KiraCmdModule *m = nullptr;
    if (!m)
        m = new KiraCmdModule();
}

} // namespace ThinkKira
#endif
