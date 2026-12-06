// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA
#include "KiraLang.h"
#include "KiraLangTable.h"
#include "KiraSettings.h"
#include <string.h>

namespace ThinkKira
{
bool english()
{
    return settings().lang == 1;
}

void setEnglish(bool on)
{
    settings().lang = on ? 1 : 0;
    saveSettings();
    settings().uiRev++;
}

static bool wordChar(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 0x80;
}

// Text einmal von links nach rechts: an jeder Wortgrenze den längsten passenden deutschen Ausdruck ersetzen
std::string tr(const char *s)
{
    if (!s || !*s || !english())
        return s ? s : "";
    std::string out;
    size_t n = strlen(s);
    out.reserve(n + 16);
    for (size_t i = 0; i < n;) {
        bool start = i == 0 || !wordChar((unsigned char)s[i - 1]) || !wordChar((unsigned char)s[i]);
        if (start) {
            bool hit = false;
            for (const auto &e : KIRA_EN) {
                size_t l = strlen(e[0]);
                if (l <= n - i && !memcmp(s + i, e[0], l) &&
                    (i + l == n || !wordChar((unsigned char)s[i + l]) || !wordChar((unsigned char)e[0][l - 1]))) {
                    out += e[1];
                    i += l;
                    hit = true;
                    break;
                }
            }
            if (hit)
                continue;
        }
        out += s[i++];
    }
    return out;
}
} // namespace ThinkKira
#endif
