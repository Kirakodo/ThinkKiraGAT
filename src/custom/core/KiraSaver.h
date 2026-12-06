// ThinkKira – eigenes Bild für den Bildschirmschoner: 200 × 200 Pixel, 1 Bit (1 = schwarz),
// zeilenweise, höchstes Bit links, 5000 Byte. Gespeichert in /kira/saver.bin.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef THINKKIRA
#include <stdint.h>
#include <string>
#include <vector>

namespace ThinkKira
{
constexpr int SAVER_W = 200, SAVER_H = 200;
constexpr uint32_t SAVER_BYTES = SAVER_W * SAVER_H / 8;

enum SaverStyle : uint8_t { SAVER_CLOCK, SAVER_LOGO, SAVER_IMAGE, SAVER_IMAGE_CLOCK, SAVER_INFO, SAVER_TEXT, SAVER_STYLES };
const char *saverStyleName(uint8_t s);
// Eine gemeinsame Auswahl „Schoner: …“ aus Stil und Logo-Zusatz (Bit 0–1 von saverLogo)
constexpr uint8_t SAVER_CHOICES = 9;
uint8_t saverChoice(uint8_t style, uint8_t logo);
void saverFromChoice(uint8_t choice, uint8_t &style, uint8_t &logo); // Bit 4 (dunkel) bleibt erhalten
const char *saverChoiceName(uint8_t choice);

bool saverImage(std::vector<uint8_t> &out); // false, wenn keins da ist
bool saverImageExists();
void saverImageBegin();
bool saverImageAppend(uint32_t offset, const char *b64); // nur passender Offset wird angehängt
uint32_t saverImageReceived();
bool saverImageFinish(std::string &err);
void saverImageRemove();
extern uint8_t saverRev; // ändert sich, wenn das Bild neu ist
} // namespace ThinkKira
#endif
