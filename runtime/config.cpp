// Membaca config.ini di folder NRO; dibuat otomatis bila belum ada.
#include "config.h"
#include "host.h"
#include <algorithm>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static const char KILAU[] = "# true = senjata tetap mengkilat di tempat teduh, false = seperti versi Wii (hanya mengkilat saat kena matahari)\nkilau_senjata = %s\n";
static bool ya(const char *v) { return !strcasecmp(v, "true") || !strcmp(v, "1"); }

static Config muat() {
    Config c;
    const std::string path = mw3_path("config.ini");
    if (FILE *f = fopen(path.c_str(), "r")) {
        char b[256], k[64], v[64];
        bool ada_kilau = false;
        while (fgets(b, sizeof b, f)) {
            if (char *p = strchr(b, '#')) *p = 0;
            if (sscanf(b, " %63[a-z_] = %63s", k, v) != 2) continue;
            if (!strcmp(k, "resolution")) c.resolusi = std::clamp(atoi(v), 0, 3);
            else if (!strcmp(k, "unlimited_ammo")) c.amunisi = ya(v);
            else if (!strcmp(k, "kilau_senjata")) { c.kilau = ya(v); ada_kilau = true; }
            else if (!strcmp(k, "profil")) c.profil = ya(v);
        }
        fclose(f);
        if (!ada_kilau && (f = fopen(path.c_str(), "a"))) {      // berkas dari versi lama: setelan barunya ditambahkan di akhir
            fprintf(f, "\n[video]\n");
            fprintf(f, KILAU, c.kilau ? "true" : "false");
            fclose(f);
        }
    } else if ((f = fopen(path.c_str(), "w"))) {
        fprintf(f, "[video]\n# 1 = asli Wii (paling ringan), 2 = 2x (bawaan), 3 = 3x, 0 = ikut layar (2 handheld, 3 dock)\nresolution = %d\n", c.resolusi);
        fprintf(f, KILAU, c.kilau ? "true" : "false");
        fprintf(f, "\n[cheat]\n# true = cadangan peluru dan granat selalu penuh (tetap harus reload), false = mati\nunlimited_ammo = %s\n", c.amunisi ? "true" : "false");
        fclose(f);
    }
    host_log("[config] resolution=%d kilau_senjata=%d unlimited_ammo=%d profil=%d", c.resolusi, c.kilau, c.amunisi, c.profil);
    return c;
}
const Config &config() {
    static const Config c = muat();
    return c;
}
