// Kontrol: tombol dan stik Switch ditampilkan ke game sebagai Classic Controller di Wii Remote 1.
// Disertakan dari guest.cpp. Yang diganti hanya fungsi WPAD/KPAD di hooks.inc; selebihnya kode game asli.
// KPADStatus 240 byte; yang dipakai: tombol Wii Remote 0..8, akselerometer 12, pointer 32, jenis perangkat 92, data Classic 96.
static uint32_t float_bits(float f) { uint32_t u; __builtin_memcpy(&u, &f, 4); return u; }

static bool g_modulSiap;   // modul campaign sudah tertaut (hooks.inc)
static void wpad_probe(CpuContext *c) {
    const bool first = c->gpr[3] == 0;
    if (c->gpr[4]) MemoryInline::Write32Slow(c->gpr[4], first ? 2 : 253);   // 2 = Classic, 253 = tidak ada
    c->gpr[3] = first ? 0 : (uint32_t)-1;                                   // -1 = WPAD_ERR_NO_CONTROLLER
}

// Tombol + melewati video layar penuh: pembuka, layar muat misi, dan video di tengah misi. Tanda "video selesai" dinyalakan persis seperti
// saat video habis sendiri, jadi game melanjutkan lewat jalur biasanya (layar muat tetap menunggu misinya selesai dimuat).
static bool lewati_video() {
    auto b = [](uint32_t a) { return MemoryInline::Read8Slow(a); };
    auto w = [](uint32_t a) { return MemoryInline::Read32Slow(a); };
    const uint32_t v = 0x8091C7D4, status = w(0x8074E3BC), layar = w(0x80732938);   // pemutar video; 1 = video pembuka, 4 = layar muat, 6 = di misi
    if (!b(v + 804) || (b(v + 1328) && w(v + 1336) != w(v + 1340))) return false;   // tidak ada video, atau sudah selesai
    if (status != 1 && status != 4 && !(status == 6 && layar && b(layar + 8))) return false;   // di misi: hanya bila cg_cinematicFullscreen
    MemoryInline::Write32Slow(v + 1336, w(v + 1332));
    MemoryInline::Write8Slow(v + 1328, 1);
    host_log("[video] dilewati (status %u)", status);
    return true;
}

static void kpad_read(CpuContext *c) {
    const uint32_t chan = c->gpr[3], at = c->gpr[4];
    if (chan != 0 || !at || (int32_t)c->gpr[5] < 1) { c->gpr[3] = 0; return; }
    HostPad p;
    host_pad_get(&p);
    static uint32_t prev;
    static int calls, logged;
    static bool telan;                                   // + yang sudah dipakai melewati video tidak ikut membuka menu jeda
    if (!(p.buttons & 0x0400)) telan = false;
    else if (telan || (!(prev & 0x0400) && g_modulSiap && lewati_video())) { telan = true; p.buttons &= ~0x0400u; }
    const uint32_t trig = p.buttons & ~prev, release = prev & ~p.buttons;
    prev = p.buttons;
    if (!calls++) host_log("[pad] game membaca kontroler (Classic Controller)");
    if (trig && logged < 40) { logged++; host_log("[pad] tombol 0x%04X pada bacaan ke-%d", trig, calls); }
    for (uint32_t i = 0; i < 240; i += 4) MemoryInline::Write32Slow(at + i, 0);
    MemoryInline::Write32Slow(at + 16, float_bits(-1.0f));             // gravitasi: remote diam mendatar
    MemoryInline::Write32Slow(at + 24, float_bits(1.0f));              // besar percepatan
    MemoryInline::Write32Slow(at + 52, float_bits(1.0f));              // cakrawala (1, 0)
    MemoryInline::Write32Slow(at + 92, (2u << 24) | 8u);               // Classic, tanpa galat, format CLASSIC
    MemoryInline::Write32Slow(at + 96, p.buttons);
    MemoryInline::Write32Slow(at + 100, trig);
    MemoryInline::Write32Slow(at + 104, release);
    MemoryInline::Write32Slow(at + 108, float_bits(p.lx));
    MemoryInline::Write32Slow(at + 112, float_bits(p.ly));
    MemoryInline::Write32Slow(at + 116, float_bits(p.rx));
    MemoryInline::Write32Slow(at + 120, float_bits(p.ry));
    MemoryInline::Write32Slow(at + 124, float_bits(p.buttons & 0x2000 ? 1.0f : 0.0f));
    MemoryInline::Write32Slow(at + 128, float_bits(p.buttons & 0x0200 ? 1.0f : 0.0f));
    c->gpr[3] = 1;
}

// WPADStatus 66 byte dalam format gabungan; game memakainya di samping KPADRead. Sementara: tanpa tombol, tanpa galat.
static void kpad_mentah(CpuContext *c) {
    const uint32_t at = c->gpr[4];
    for (uint32_t i = 0; i < 66; i++) MemoryInline::Write8Slow(at + i, 0);
    MemoryInline::Write8Slow(at + 40, c->gpr[3] ? 253 : 2);                  // jenis perangkat
    MemoryInline::Write8Slow(at + 41, c->gpr[3] ? 0xFF : 0);                 // galat
}
