#ifndef __SWITCH__
uint32_t sim_baca(const char *path, uint32_t at, uint32_t n);   // sim/host.cpp
#endif
// Pembacaan disc: FST asli (fst.bin) dimuat ke memori guest agar DVDOpen bawaan game bekerja,
// lalu DVDRead* dilayani dari folder game/ di SD. Disertakan dari guest.cpp.
namespace {
struct DiscFile { uint32_t start, size; std::string path; };   // start = offset disc >> 2
std::vector<DiscFile> g_disc;
std::string g_gameDir;
}

static uint32_t be32(const uint8_t *p) { return (uint32_t(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }

extern "C" int guest_load_fst(const char *fstPath, const char *gameDir) {
    FILE *f = std::fopen(fstPath, "rb");
    if (!f) { host_log("tidak bisa membuka %s", fstPath); return 1; }
    std::vector<uint8_t> d;
    uint8_t buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) d.insert(d.end(), buf, buf + n);
    std::fclose(f);
    const uint32_t count = d.size() >= 12 ? be32(&d[8]) : 0;
    if (!count || count > d.size() / 12 || d.size() > 0x200000) { host_log("fst.bin tidak valid"); return 2; }
    const uint32_t names = count * 12;
    g_gameDir = gameDir;
    nand_set_root(gameDir);
    std::vector<std::pair<std::string, uint32_t>> dirs{{"", count}};
    for (uint32_t i = 1; i < count; i++) {
        while (dirs.size() > 1 && i >= dirs.back().second) dirs.pop_back();
        const uint32_t a = be32(&d[i * 12]), b = be32(&d[i * 12 + 4]), c = be32(&d[i * 12 + 8]);
        std::string name;
        for (size_t p = names + (a & 0xFFFFFF); p < d.size() && d[p]; p++) name += static_cast<char>(d[p]);
        const std::string path = dirs.back().first + "/" + name;
        if (a >> 24) dirs.push_back({path, c});
        else g_disc.push_back({b, c, path});
    }
    // FST ditaruh di ujung atas MEM1, seperti yang dilakukan apploader
    const uint32_t size = (static_cast<uint32_t>(d.size()) + 31) & ~31u, at = 0x817FE000u - size;
    for (uint32_t i = 0; i < d.size(); i++) MemoryInline::Write8Slow(at + i, d[i]);
    MemoryInline::Write32Slow(0x80000034, at);      // arena hi
    MemoryInline::Write32Slow(0x80000038, at);      // lokasi FST
    MemoryInline::Write32Slow(0x8000003C, size);
    host_log("[dvd] FST dimuat: %zu file di 0x%08X", g_disc.size(), at);
    return 0;
}

// baca `len` byte dari file yang diwakili DVDFileInfo ke memori guest
static pthread_mutex_t g_dvdBaca = PTHREAD_MUTEX_INITIALIZER;   // satu pembacaan pada satu saat
static uint32_t dvd_baca(uint32_t start, uint32_t dst, uint32_t len, uint32_t offset) {
    for (const DiscFile &e : g_disc) {
        if (e.start != start) continue;
#ifndef __SWITCH__
        offset = sim_baca(e.path.c_str(), offset, len);   // hanya simulasi: catat bagian data yang belum dikirim
#endif
        // file dibiarkan terbuka: membuka ulang di SD lambat, dan musik membaca potongan terus-menerus
        static std::vector<std::pair<uint32_t, FILE *>> open;
        FILE *f = nullptr;
        for (auto &o : open)
            if (o.first == start) f = o.second;
        if (!f && (f = std::fopen((g_gameDir + e.path).c_str(), "rb"))) {
            if (open.size() >= 8) { std::fclose(open.front().second); open.erase(open.begin()); }
            open.push_back({start, f});
        }
        if (!f) host_log("[dvd] file tidak ada: %s (diisi nol)", e.path.c_str());
        else std::fseek(f, offset, SEEK_SET);
        const uint64_t t0 = host_us();
        // dibaca per potongan besar lalu disalin sekaligus: menyalin byte demi byte membuat loading tersendat
        static uint8_t buf[256 * 1024];
        uint8_t *ram = const_cast<uint8_t *>(guest_ptr(dst, len));   // NULL bila tujuan bukan RAM utuh
        for (uint32_t done = 0; done < len;) {
            const uint32_t want = std::min<uint32_t>(sizeof buf, len - done);
            const size_t got = f ? std::fread(buf, 1, want, f) : 0;
            std::memset(buf + got, 0, want - got);
            if (ram) std::memcpy(ram + done, buf, want);
            else for (uint32_t i = 0; i < want; i++) MemoryInline::Write8Slow(dst + done + i, buf[i]);
            done += want;
        }
        const uint64_t lama = host_us() - t0;
        static int lambat;
        if (lama > 100000 && lambat++ < 200) host_log("[dvd] lambat %llu ms untuk %u KB dari %s", (unsigned long long)(lama / 1000), len >> 10, e.path.c_str());
        g_perf[PERF_DISC] += lama;
        return len;
    }
    host_log("[dvd] tidak ada file dengan awal 0x%08X", start);
    return 0xFFFFFFFFu;
}
static uint32_t dvd_read(uint32_t info, uint32_t dst, uint32_t len, uint32_t offset) {
    MemoryInline::Write32Slow(info + 0x0C, 0);      // state = selesai
    const uint32_t start = MemoryInline::Read32Slow(info + 0x30);
    pthread_mutex_lock(&g_dvdBaca);
    const uint32_t r = dvd_baca(start, dst, len, offset);
    pthread_mutex_unlock(&g_dvdBaca);
    return r;
}
// Pembacaan async dikerjakan thread sendiri supaya game tidak berhenti menunggu kartu SD (musik dan suara dibaca terus selama bermain).
// Di Wii, callback pembacaan datang lewat interupsi, belakangan. Di sini diantar saat game menganggur atau disela (vi.inc).
namespace {
struct DvdKerja { uint32_t cb, info, start, dst, len, offset; };
struct DvdDone { uint32_t cb, result, info; };
std::deque<DvdKerja> g_dvdKerja;   // termasuk yang sedang dibaca
std::deque<DvdDone> g_dvdDone;
pthread_mutex_t g_dvdKunci = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t g_dvdAda = PTHREAD_COND_INITIALIZER, g_dvdBeres = PTHREAD_COND_INITIALIZER;
}
static int g_dvdSisa;   // belum dibaca + belum diantar; dibaca tanpa kunci di jalur sela
static bool dvd_antre() { return __atomic_load_n(&g_dvdSisa, __ATOMIC_ACQUIRE) != 0; }
static void dvd_satu() {   // kerjakan kepala antrean; g_dvdKunci dipegang pemanggil
    const DvdKerja k = g_dvdKerja.front();
    pthread_mutex_unlock(&g_dvdKunci);
    pthread_mutex_lock(&g_dvdBaca);
    const uint32_t r = dvd_baca(k.start, k.dst, k.len, k.offset);
    pthread_mutex_unlock(&g_dvdBaca);
    pthread_mutex_lock(&g_dvdKunci);
    g_dvdKerja.pop_front();
    g_dvdDone.push_back({k.cb, r, k.info});
    pthread_cond_signal(&g_dvdBeres);
}
static void *dvd_pekerja(void *) {
    pasang_dasar();
#ifdef __SWITCH__
    svcSetThreadCoreMask(0xFFFF8000u, 0, 1u << 0);   // hampir selalu hanya menunggu kartu SD
    svcSetThreadPriority(0xFFFF8000u, 0x2D);
#endif
    pthread_mutex_lock(&g_dvdKunci);
    for (;;) {
        while (g_dvdKerja.empty()) pthread_cond_wait(&g_dvdAda, &g_dvdKunci);
        dvd_satu();
    }
}
static bool dvd_deliver(CpuContext *c) {
    static bool delivering;   // callback tidak saling menyela, seperti interupsi
    if (delivering || !dvd_antre()) return false;
    pthread_mutex_lock(&g_dvdKunci);
    const bool ada = !g_dvdDone.empty();
    DvdDone d{};
    if (ada) { d = g_dvdDone.front(); g_dvdDone.pop_front(); __atomic_sub_fetch(&g_dvdSisa, 1, __ATOMIC_ACQ_REL); }
    pthread_mutex_unlock(&g_dvdKunci);
    if (!ada) return false;
    delivering = true;
    MemoryInline::Write32Slow(d.info + 0x0C, 0);    // state = selesai
    ios_reply(c, d.cb, d.result, d.info);
    delivering = false;
    return true;
}
static void dvd_habiskan(CpuContext *c) {   // batal: tunggu yang sedang dibaca, lalu antar semuanya
    pthread_mutex_lock(&g_dvdKunci);
    while (!g_dvdKerja.empty()) pthread_cond_wait(&g_dvdBeres, &g_dvdKunci);
    pthread_mutex_unlock(&g_dvdKunci);
    while (dvd_deliver(c)) {}
}
static void dvd_read_async(CpuContext *c) {
    static const bool ada = [] {
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 128u << 10);
        pthread_t t;
        const int r = pthread_create(&t, &at, dvd_pekerja, nullptr);
        pthread_attr_destroy(&at);
        return r == 0;
    }();
    const uint32_t info = c->gpr[3];
    const DvdKerja k{c->gpr[7], info, MemoryInline::Read32Slow(info + 0x30), c->gpr[4], c->gpr[5], c->gpr[6]};
    MemoryInline::Write32Slow(info + 0x0C, 1);      // state = sibuk sampai callback diantar
    pthread_mutex_lock(&g_dvdKunci);
    __atomic_add_fetch(&g_dvdSisa, 1, __ATOMIC_ACQ_REL);
    g_dvdKerja.push_back(k);
    if (ada) pthread_cond_signal(&g_dvdAda);
    else dvd_satu();
    pthread_mutex_unlock(&g_dvdKunci);
    c->gpr[3] = 1;
}
