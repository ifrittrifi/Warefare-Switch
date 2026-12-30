// Cheat dari config.ini bagian [cheat]. Batas tiap senjata dihitung fungsi game sendiri, sama dengan perintah skrip givemaxammo.
static uint32_t g32(uint32_t a) { return MemoryInline::Read32Slow(a); }
static void p32(uint32_t a, uint32_t v) { MemoryInline::Write32Slow(a, v); }
// panggil fungsi game dari dalam hook; register pemanggil tidak berubah
static uint32_t game(CpuContext *c, uint32_t f, uint32_t a, uint32_t b, uint32_t d = 0, uint32_t e = 0) {
    const TranslatedFunctionInfo *t = TranslatedFunctionRegistry::FindByAddressPtr(f);
    if (!t) { host_log("[cheat] fungsi 0x%08X tidak ada", f); return 0; }
    const CpuContext simpan = *c;
    c->gpr[1] -= 0x100; p32(c->gpr[1], simpan.gpr[1]);
    c->gpr[3] = a; c->gpr[4] = b; c->gpr[5] = d; c->gpr[6] = e;
    t->rawCpuInvoker(c);
    const uint32_t r = c->gpr[3];
    *c = simpan;
    return r;
}
// playerState: +540 senjata yang dibawa [15], +828 cadangan {jenis, jumlah} [15], +948 magasin {jenis, kanan, kiri} [15]
static void isi_amunisi(CpuContext *c, uint32_t ps) {
    const uint32_t bantu = c->gpr[1] - 0x40;          // dua kata sementara di bawah tumpukan pemanggil (game() turun 0x100)
    for (uint32_t i = 0; i < 15; i++) {
        const uint32_t w = g32(ps + 540 + 4 * i);
        const uint32_t def = w & 255 ? g32(0x808BEC08 + 4 * (w & 255)) : 0;
        if (!def) continue;
        uint32_t jenisUtama = 0;
        for (uint32_t alt = 0; alt < 2; alt++) {      // 1 = mode kedua, mis. pelontar granat di bawah laras
            p32(bantu, w); p32(bantu + 4, 0);
            const uint32_t jenis = game(c, 0x805A7368, bantu, alt);
            if (alt && jenis == jenisUtama) break;    // tidak punya mode kedua
            jenisUtama = jenis;
            p32(bantu, w);
            if (game(c, 0x805A75A0, bantu, alt)) {    // tanpa cadangan: granat. Alat misi seperti peledak (kelas lempar 0) dibiarkan
                if (alt || !g32(def + 64)) continue;
                p32(bantu, w);
                const uint32_t penuh = game(c, 0x805ADA54, ps, bantu, alt);
                for (uint32_t k = ps + 948; k < ps + 948 + 15 * 12; k += 12)
                    if (g32(k) == jenis && int32_t(g32(k + 4)) < int32_t(penuh)) p32(k + 4, penuh);
            } else {                                  // cadangan penuh; isi magasin tidak disentuh, jadi reload tetap perlu
                p32(bantu, w);
                const uint32_t cad = game(c, 0x805A6FE4, bantu, alt);
                p32(bantu, w); p32(bantu + 4, 0);
                const uint32_t penuh = game(c, 0x805A79F8, ps, bantu, alt, bantu + 4);
                for (uint32_t k = ps + 828; cad && k < ps + 828 + 15 * 8; k += 8)
                    if (g32(k) == cad && int32_t(g32(k + 4)) < int32_t(penuh)) p32(k + 4, penuh);
            }
        }
    }
}
ASLI(8045F654)
extern "C" void __wrap_func_8045F654(CpuContext *c) {      // pemroses pemain di server, tiap frame; r3 = entitas pemain
    const uint32_t pemain = c->gpr[3];
    __real_func_8045F654(c);
    if (const uint32_t ps = config().amunisi ? g32(pemain + 284) : 0) isi_amunisi(c, ps);
}
