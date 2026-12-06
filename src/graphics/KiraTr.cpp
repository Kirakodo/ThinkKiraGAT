// ThinkKira GAT – Übersetzung der Geräteoberfläche (Englisch → Deutsch), siehe KiraTr.h.
// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && HAS_SCREEN
#include "KiraTr.h"
#include "KiraTrTable.h"
#include "NodeDB.h"
#include <string.h>

static constexpr size_t KIRA_N = sizeof(KIRA_DE) / sizeof(KIRA_DE[0]);

bool kiraGerman()
{
    return uiconfig.language == meshtastic_Language_GERMAN;
}

static inline bool isWordChar(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (uint8_t)c >= 0x80;
}

// Ganzer Text bekannt: direkt den festen deutschen Text zurückgeben (bleibt gültig, z. B. für Menü-Einträge)
static const char *exact(const char *s)
{
    for (size_t i = 0; i < KIRA_N; i++)
        if (s[0] == KIRA_DE[i][0][0] && strcmp(s, KIRA_DE[i][0]) == 0)
            return KIRA_DE[i][1];
    return nullptr;
}

// Teile ersetzen (an Wortgrenzen, längste zuerst) in einen von mehreren Puffern
static const char *phrases(const char *s)
{
    static char bufs[8][192];
    static uint8_t next = 0;
    char *out = bufs[next];
    const size_t cap = sizeof(bufs[0]) - 1;
    size_t o = 0;
    bool changed = false;
    for (const char *p = s; *p && o < cap;) {
        const bool boundary = (p == s) || !isWordChar(p[-1]);
        bool hit = false;
        for (size_t i = 0; i < KIRA_N; i++) {
            const char *k = KIRA_DE[i][0];
            if (k[0] != *p || (isWordChar(k[0]) && !boundary))
                continue;
            const size_t kl = strlen(k);
            if (strncmp(p, k, kl) != 0 || (isWordChar(k[kl - 1]) && isWordChar(p[kl])))
                continue;
            const char *v = KIRA_DE[i][1];
            const size_t vl = strlen(v);
            const size_t n = (o + vl > cap) ? cap - o : vl;
            memcpy(out + o, v, n);
            o += n;
            p += kl;
            hit = changed = true;
            break;
        }
        if (!hit)
            out[o++] = *p++;
    }
    out[o] = '\0';
    if (!changed)
        return s;
    next = (next + 1) % 8;
    return out;
}

const char *kiraTr(const char *s)
{
    if (!s || !*s || !kiraGerman())
        return s;
    if (const char *e = exact(s))
        return e;
    return phrases(s);
}

String kiraTr(const String &s)
{
    if (s.length() == 0 || !kiraGerman())
        return s;
    return String(kiraTr(s.c_str()));
}
#endif
