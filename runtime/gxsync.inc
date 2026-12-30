// Sinkronisasi frame. "GPU sampai" berarti pengurai (gx.cpp) sudah melewati titik itu di aliran FIFO.
// GXDrawDone menunggu di gx_selesai_tunggu. Token yang ditulis kode game (BP 0x47/0x48) dicatat pengurai: nilainya dibaca lewat
// register PE_TOKEN (memory.cpp), dan token berinterupsi memanggil callback GXSetDrawSyncCallback. Disertakan dari guest.cpp.
static void sela(CpuContext *c);   // vi.inc
static bool gx_selesai_belum() { return gx_token_menunggu(); }
static void gx_selesai_antar(CpuContext *c) {
    uint32_t t;
    for (int i = 0; i < 16 && gx_token_ambil(&t); i++) ios_reply(c, MemoryInline::Read32Slow(kTokenCB), t, 0);
}
static void gx_selesai_tunggu(CpuContext *c) {      // GXDrawDone
    const uint64_t nomor = gx_kirim();
    while (!gx_tunggu(nomor, 1000)) sela(c);
    MemoryInline::Write8Slow(kDrawDone, 1);
    ios_reply(c, MemoryInline::Read32Slow(kDrawDoneCB), 0, 0);
}
