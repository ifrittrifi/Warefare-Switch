// Membaca config.ini di folder NRO; dibuat otomatis bila belum ada.
#include "config.h"
#include "host.h"
#include <algorithm>
#include <stdio.h>
#include <string.h>

static Config muat() {
    Config c;
    const std::string path = mw3_path("config.ini");
    if (FILE *f = fopen(path.c_str(), "r")) {
        char b[256], k[64], v[64];
        while (fgets(b, sizeof b, f)) {
            if (char *p = strchr(b, '#')) *p = 0;
            if (sscanf(b, " %63[a-z_] = %63s", k, v) != 2) continue;
            if (!strcmp(k, "resolution")) c.resolusi = std::clamp(atoi(v), 0, 3);
            else if (!strcmp(k, "unlimited_ammo")) c.amunisi = !strcmp(v, "1") || !strcmp(v, "true");
            else if (!strcmp(k, "profil")) c.profil = !strcmp(v, "1") || !strcmp(v, "true");
        }
        fclose(f);
    } else if ((f = fopen(path.c_str(), "w"))) {
        fprintf(f, "[video]\n# 1 = asli Wii (paling ringan), 2 = 2x (bawaan), 3 = 3x, 0 = ikut layar (2 handheld, 3 dock)\nresolution = %d\n"
                   "\n[cheat]\n# 1 = cadangan peluru dan granat selalu penuh (tetap harus reload), 0 = mati\nunlimited_ammo = %d\n", c.resolusi, c.amunisi);
        fclose(f);
    }
    host_log("[config] resolution=%d unlimited_ammo=%d profil=%d", c.resolusi, c.amunisi, c.profil);
    return c;
}
const Config &config() {
    static const Config c = muat();
    return c;
}
