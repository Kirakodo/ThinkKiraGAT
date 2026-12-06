// ThinkKira GAT – Geräteoberfläche auf Deutsch (umschaltbar auf Englisch über uiconfig.language).
// Wird per build_src_flags „-include graphics/KiraTr.h“ in jede Quelldatei des Projekts geladen:
// zuerst OLEDDisplay.h (damit die Bibliothek unverändert bleibt), danach leiten die Makros alle Texte, die
// gezeichnet oder vermessen werden, durch kiraTr(). Nachrichten-Inhalte laufen über EmoteRenderer (dort aus).
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#if defined(__cplusplus) && defined(THINKKIRA_GAT)
#include <Arduino.h>
#include <OLEDDisplay.h>

bool kiraGerman();
const char *kiraTr(const char *s);
inline const char *kiraTr(char *s)
{
    return kiraTr((const char *)s);
}
String kiraTr(const String &s);

#define KIRA_TR(s) kiraTr(s)
#define drawString(x, y, s) drawString(x, y, kiraTr(s))
#define drawStringMaxWidth(x, y, w, s) drawStringMaxWidth(x, y, w, kiraTr(s))
// getStringWidth(text) wird übersetzt; die Formen mit Länge (Teilstücke) bleiben unverändert
#define KIRA_W_SEL(_1, _2, _3, N, ...) N
#define KIRA_W1(s) kiraTr(s)
#define KIRA_W2(s, l) s, l
#define KIRA_W3(s, l, b) s, l, b
#define getStringWidth(...) getStringWidth(KIRA_W_SEL(__VA_ARGS__, KIRA_W3, KIRA_W2, KIRA_W1, )(__VA_ARGS__))
#else
#define KIRA_TR(s) (s)
#endif
