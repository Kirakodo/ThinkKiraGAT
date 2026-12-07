// ThinkKiraGAT – Offline-Karte (.tkm wie ThinkKiraM5) im externen QSPI-Flash des GAT562 (IS25LP080D, 1 MB).
// Aufbau im Flash: Sektor 0 = Kennung + Größe, ab 4096 die Kartendatei unverändert.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

namespace ThinkKira
{

// Objekt-Typen – müssen zu mapgen (ThinkKiraM5 tools/mapgen) passen
enum MapType : uint8_t {
    MT_MAJOR = 1,
    MT_MINOR = 2,
    MT_RESIDENTIAL = 3,
    MT_TRACK = 4,
    MT_PATH = 5,
    MT_RAIL = 6,
    MT_WATERWAY = 7,
    MT_WATERSHORE = 8,
    MT_CITY = 20,
    MT_TOWN = 21,
    MT_VILLAGE = 22,
    MT_SUBURB = 23,
    MT_POI = 24,
};

struct MapHeader {
    uint16_t version = 0, level = 0;
    int32_t latMin = 0, lonMin = 0, latMax = 0, lonMax = 0; // 1e-7 Grad
    uint16_t nx = 0, ny = 0;
};

class KiraMapFile
{
  public:
    bool available(); // Karte vorhanden und gültig
    const MapHeader &header() { return hdr; }
    uint32_t fileSize() const { return size; }
    bool readTile(int tx, int ty, std::vector<uint8_t> &out);
    uint32_t storageBytes(); // Größe des Kartenspeichers, 0 = kein Chip gefunden
    uint32_t chipId();
    void hold();    // QSPI für mehrere Zugriffe offen halten (z. B. ein Kartenbild)
    void release();

    // Empfang (Befehle mapb/mapd/mape/mapx wie ThinkKiraM5)
    bool beginUpload(uint32_t bytes, std::string &error);
    bool appendBase64(const char *b64);
    bool finishUpload(std::string &error);
    bool remove();
    uint32_t received() const { return upBytes; }
    uint32_t expected() const { return upExpected; }
    bool isUploading() const { return uploading; }
    uint8_t rev = 0; // ändert sich, wenn eine neue Karte da ist

  private:
    bool checked = false, ok = false;
    MapHeader hdr;
    uint32_t size = 0;
    uint32_t upExpected = 0, upBytes = 0;
    bool uploading = false;
};

KiraMapFile &mapFile();

} // namespace ThinkKira
