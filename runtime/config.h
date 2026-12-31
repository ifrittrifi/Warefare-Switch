// Setelan pemain: config.ini di folder NRO, dibuat otomatis bila belum ada.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string>

#ifdef __SWITCH__
#define MW3_DIR "sdmc:/switch/Warefare-Switch"
#else
#define MW3_DIR (getenv("SIM_DIR") ? getenv("SIM_DIR") : ".")
#endif
inline std::string mw3_path(const char *nama) { return std::string(MW3_DIR) + "/" + nama; }

struct Config {
    int resolusi = 2;               // 0 = ikut layar, 1 = 640x528, 2 = 2x, 3 = 3x
    bool kilau = true;              // senjata tetap mengkilat di tempat teduh (tambahan; aslinya hanya saat kena matahari)
    bool profil = false;
    // cheat (curang.inc): semua cheat harus mati secara bawaan
    bool amunisi = false;           // cadangan peluru dan granat selalu penuh, tetap harus reload
};
const Config &config();             // dibaca sekali
