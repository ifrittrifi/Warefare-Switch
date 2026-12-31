// Fungsi SDK yang diganti atau dicatat (lewat -Wl,--wrap). Nama dan alamat: mw3-simbol.txt.
TRACE(800AB0F0, "OSInit")
TRACE(800B2070, "__OSInterruptInit")
TRACE(800B58E0, "__OSThreadInit")
// perpindahan thread (threads.inc)
ASLI(800B61A0)
SKIP(800B61A0, "OSCreateThread", (thread_forget(c->gpr[3]), __real_func_800B61A0(c)))
extern "C" void __wrap_func_800ADA20(CpuContext *c) { thread_save_context(c); }
extern "C" void __wrap_func_800ADAA0(CpuContext *c) { thread_load_context(c); }
// tempat menyela thread yang berputar tanpa tidur (vi.inc)
ASLI(800B2010)
extern "C" void __wrap_func_800B2010(CpuContext *c) { __real_func_800B2010(c); sela(c); }   // OSRestoreInterrupts
ASLI(800BF4B0)
extern "C" void __wrap_func_800BF4B0(CpuContext *c) { sela(c); __real_func_800BF4B0(c); }   // VIGetRetraceCount
ASLI(800B78B0)
extern "C" void __wrap_func_800B78B0(CpuContext *c) { sela(c); __real_func_800B78B0(c); }   // OSGetTime: putaran tunggu berbatas waktu
ASLI(800B78D0)
extern "C" void __wrap_func_800B78D0(CpuContext *c) { sela(c); __real_func_800B78D0(c); }   // OSGetTick
// Kode campaign yang berputar menunggu thread atau callback lain tanpa memanggil apa pun yang bisa menyela. Ditunggu di sini
// sebelum fungsinya jalan: hanya satu thread game yang jalan pada satu saat, jadi nilainya tidak berubah lagi sesudahnya.
ASLI(8060CC5C)
extern "C" void __wrap_func_8060CC5C(CpuContext *c) { sela(c); __real_func_8060CC5C(c); }   // tulisan NAND sedang jalan? (0x8056B63C)
static void tunggu_nilai(CpuContext *c, uint32_t a, uint32_t v) { while (MemoryInline::Read32Slow(a) == v) sela(c); }
ASLI(806370E4)
extern "C" void __wrap_func_806370E4(CpuContext *c) { if (c->gpr[7]) tunggu_nilai(c, c->gpr[3] + 40, 3); __real_func_806370E4(c); }
ASLI(8064FC68)
extern "C" void __wrap_func_8064FC68(CpuContext *c) { if (c->gpr[6]) tunggu_nilai(c, c->gpr[3] + 40, 1); __real_func_8064FC68(c); }
SKIP(8060FCA8, "tutup_hid", (void)0)   // HIDClose: perangkat USB tidak pernah ada, callback-nya tidak akan datang
// setjmp/longjmp: mesin skrip dan Com_Error memakainya untuk keluar dari banyak fungsi sekaligus (galat skrip kecil itu biasa, game
// melanjutkan sesudahnya). Tumpukan host harus ikut mundur; titiknya disimpan pemanggil setjmp (tools/susun_panggilan.py).
static std::unordered_map<uint32_t, jmp_buf *> g_titik;
extern "C" jmp_buf *mw3_titik(uint32_t a) { jmp_buf *&t = g_titik[a]; if (!t) t = static_cast<jmp_buf *>(calloc(1, sizeof(jmp_buf))); return t; }
ASLI(8005F5B0)
extern "C" void __wrap_func_8005F5B0(CpuContext *c) { __real_func_8005F5B0(c); }   // hanya agar tidak disalin ke pemanggilnya
ASLI(8005F6B4)
SKIP(8005F6B4, "longjmp", ([](CpuContext *x) {
    const uint32_t a = x->gpr[3];
    const auto t = g_titik.find(a);
    static int n;
    if (n++ < 4) { host_log("[lompat] longjmp ke 0x%08X", a); thread_chain("dari", x->lr, x->gpr[1]); }
    if (t == g_titik.end()) { host_log("[fatal] longjmp ke 0x%08X tanpa setjmp", a); host_guest_halt(); }
    __real_func_8005F6B4(x);
    longjmp(*t->second, 1);
}(c)))
// pemuat modul: kode campaign diterjemahkan untuk satu alamat tetap, jadi alamat lain harus dihentikan di sini
ASLI(800B2DB0)
SKIP(800B2DB0, "OSLinkFixed", ([](CpuContext *x) {
    const uint32_t modul = x->gpr[3], bss = x->gpr[4], id = MemoryInline::Read32Slow(modul);
    host_log("[modul] id=%u di 0x%08X bss=0x%08X", id, modul, bss);
    if (modul != kModul || id != 1) { host_log("[fatal] modul harus id 1 di 0x%08X", uint32_t(kModul)); host_guest_halt(); }
    __real_func_800B2DB0(x);
    host_log("[modul] tertaut, hasil=%u", x->gpr[3]);
    g_modulSiap = x->gpr[3] != 0;
}(c)))
// disc
ASLI(800CA4F0)
SKIP(800CA4F0, "DVDOpen", ([](CpuContext *x) { const std::string n = guest_str(x->gpr[3]); __real_func_800CA4F0(x); host_log("[dvd] buka \"%s\"%s", n.c_str(), x->gpr[3] ? "" : " (tidak ada)"); }(c)))
SKIP(800CA760, "DVDReadAsyncPrio", dvd_read_async(c))
SKIP(800CA850, "DVDReadPrio", c->gpr[3] = dvd_read(c->gpr[3], c->gpr[4], c->gpr[5], c->gpr[6]))
// sibuk selama ada bacaan yang callback-nya belum diantar: Bink memakai ini supaya tidak meminta bagian yang sama dua kali
SKIP(800CEE40, "DVDGetDriveStatus", (sela(c), c->gpr[3] = dvd_antre() ? 1 : 0))
SKIP(800CF2B0, "DVDCancel", ([](CpuContext *x) { dvd_habiskan(x); x->gpr[3] = 0; }(c)))
SKIP(800CEF40, "DVDCancelAsync", ([](CpuContext *x) { dvd_habiskan(x); ios_reply(x, x->gpr[4], 0, x->gpr[3]); x->gpr[3] = 1; }(c)))
// grafis. Token (GXSetDrawSync) ditulis kode game langsung ke FIFO, jadi ditangani pengurai (gxsync.inc).
TRACE(800C2520, "GXInit")
ASLI(800C63E0)
SKIP(800C63E0, "GXCopyDisp", (__real_func_800C63E0(c), gx_flush()))
SKIP(800C5270, "GXDrawDone", gx_selesai_tunggu(c))
SKIP(800C50A0, "GXAbortFrame", (void)0)
// suara: chip DSP tidak ada, pencampurannya di ax.inc
SKIP(800ACE50, "__OSInitAudioSystem", (void)0)
SKIP(800D35A0, "__AI_SRC_INIT", (void)0)
SKIP(800D5480, "__AXOutInitDSP", (void)0)
extern "C" void __wrap_func_800D31F0(CpuContext *c) { g_aiAlamat = c->gpr[3] & 0x3FFFFFFF; g_aiPanjang = c->gpr[4]; }   // AIInitDMA
// IOS
SKIP(800E6890, "IOS_Open", c->gpr[3] = ios_open_path(c->gpr[3]))
SKIP(800E6770, "IOS_OpenAsync", ios_open_async(c))
SKIP(800E6A80, "IOS_Close", ios_close(c, false))
SKIP(800E69C0, "IOS_CloseAsync", ios_close(c, true))
SKIP(800E7260, "IOS_Ioctl", ios_ioctl(c))
SKIP(800E7120, "IOS_IoctlAsync", ios_ioctl_async(c))
SKIP(800E75C0, "IOS_Ioctlv", ios_ioctlv(c))
SKIP(800E74D0, "IOS_IoctlvAsync", ios_ioctlv_async(c))
SKIP(800E6B30, "IOS_ReadAsync", ios_rw(c, true, false))
SKIP(800E6C30, "IOS_Read", ios_rw(c, false, false))
SKIP(800E6D40, "IOS_WriteAsync", ios_rw(c, true, true))
SKIP(800E6E40, "IOS_Write", ios_rw(c, false, true))
SKIP(800E6F50, "IOS_SeekAsync", ios_seek_async(c))
// Wii Remote: Bluetooth tidak ada; kontroler selalu terpasang di kanal 1 (pad.inc)
SKIP(800FF560, "WUDInit", c->gpr[3] = 0)
SKIP(800ED9D0, "WPADGetStatus", c->gpr[3] = 3)   // WPAD_STATE_SETUP
SKIP(800EECF0, "WPADProbe", wpad_probe(c))
SKIP(800EEF50, "WPADSetDataFormat", c->gpr[3] = 0)
SKIP(800F1630, "WPADControlDpd", c->gpr[3] = 0)
SKIP(800EF070, "WPADGetInfoAsync", c->gpr[3] = uint32_t(-1))
SKIP(801057F0, "KPADRead", kpad_read(c))
SKIP(80107370, "KPADGetUnifiedWpadStatus", kpad_mentah(c))
SKIP(800EEBF0, "WPADDisconnect", (void)0)
SKIP(800EF3E0, "WPADControlLed", c->gpr[3] = 0)
SKIP(800EF3A0, "WPADIsMotorEnabled", c->gpr[3] = 0)
SKIP(800EF290, "WPADControlMotor", (void)0)
// pesan game: dicatat sekali tiap jenis dan isi (di Wii eceran tidak tampil di mana pun)
static void pesan_game(CpuContext *c, const char *jenis) {
    static std::set<std::pair<uint32_t, uint32_t>> sudah;
    if (sudah.size() > 300 || !sudah.insert({c->gpr[3], c->lr}).second) return;
    std::string teks = guest_str(c->gpr[3]);
    for (char &ch : teks) if (ch == '\n' || ch == '\r') ch = ' ';
    std::string isi;
    if (jenis[2] == 'R') {   // OSReport: argumen register pertama; yang berupa teks ditampilkan
        for (int r = 4; r <= 8; r++) {
            const std::string s = guest_ptr(c->gpr[r], 4) ? guest_str(c->gpr[r]) : "";
            bool cetak = s.size() > 1;
            for (unsigned char ch : s) if ((ch < 32 && ch != '\n') || ch > 126) cetak = false;
            char b[16]; snprintf(b, sizeof b, " %X", c->gpr[r]);
            isi += cetak ? " \"" + s + "\"" : std::string(b);
        }
    }
    host_log("[game] %s lr=0x%08X: %s |%s", jenis, c->lr, teks.c_str(), isi.c_str());
}
SKIP(800AE010, "OSReport", pesan_game(c, "OSReport"))
SKIP(800AE090, "OSVReport", pesan_game(c, "OSVReport"))
SKIP(800AA480, "PPCHalt", (host_log("[galat] PPCHalt lr=0x%08X", c->lr), thread_report(c->gpr[1]), host_guest_halt()))
// assert milik pemuat: (teks, berkas, baris)
SKIP(8000DE2C, "assert_pemuat", (host_log("[galat] assert \"%s\" %s:%u lr=0x%08X", guest_str(c->gpr[3]).c_str(), guest_str(c->gpr[4]).c_str(), c->gpr[5], c->lr), thread_report(c->gpr[1]), host_guest_halt()))

// Pengurai gambar bekerja sejajar dengan game. Aslinya, sesudah mengirim semua perintah gambar di ujung frame, game diam menunggu
// GPU selesai (806898CC -> 8069F3D8). Di Wii game menunggu di sini tiap akhir frame; di port ini berarti menunggu pengurai 13-25 ms.
// Penampung datanya ganda: selama satu frame penuh game tidak menulis satu byte pun yang dibaca pengurai untuk frame sebelumnya (diukur
// dengan mengunci semua halaman yang dibaca pengurai, 60 frame lebih sambil bergerak dan menembak). Jadi selama bermain yang ditunggu di
// sini cukup frame SEBELUMNYA, yang hampir selalu sudah selesai.
extern "C" void func_8069DDCC(CpuContext *);   // catatan GPU selesai sampai tanda ini
static uint64_t g_tundaNomor;   // 0 = tidak ada frame yang belum ditunggu
static void gx_tunda_selesai(CpuContext *c) {
    if (!g_tundaNomor) return;
    while (!gx_tunggu(g_tundaNomor, 1000)) sela(c);
    g_tundaNomor = 0;
    const uint32_t tanda = gx_token() & 0xFFFF;   // catatan frame yang selesai: penampung vertex yang boleh dipakai lagi
    if ((tanda & 0xFF00) != 0xDE00 && (tanda & 0xFF00) != 0xDF00) return;
    const CpuContext lama = *c;
    c->gpr[3] = tanda;
    func_8069DDCC(c);
    *c = lama;
}
ASLI(8069F3D8)
SKIP(8069F3D8, "R_WaitGPU", ([](CpuContext *x) {
    gx_tunda_selesai(x);
    if (x->lr != 0x80689B00 || MemoryInline::Read32Slow(0x8074E3BC) != 6) { __real_func_8069F3D8(x); return; }   // hanya di misi
    g_tundaNomor = gx_kirim();
    MemoryInline::Write8Slow(0x80946614, 1);
    x->gpr[3] = 0;   // tidak kehabisan waktu
}(c)))
// pemecah kendala fisika: rumus yang sama langsung di register vektor (fisika.inc)
ASLI(804F6B78)
extern "C" void __wrap_func_804F6B78(CpuContext *c) { fisika(c, __real_func_804F6B78, 0x806B44A0); }
