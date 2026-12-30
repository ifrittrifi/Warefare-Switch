// Simulasi di PC (x86-64): pengganti runtime/main.cpp milik Switch.
// Pakai: sim <main.dol> <detik> <fst.bin> <folder files> [skrip tombol]. Config dan save di SIM_DIR.
//
// Skrip, satu perintah per baris:
//   jeda (proses berhenti sampai SIGCONT, jam ikut berhenti) | tunggu TEKS (sampai muncul di log, paling lama 60 detik)
//   wait MS | press TOMBOL MS | potret NAMA.ppm | poke ALAMAT KATA | quit
#include "alamat.h"
#include "config.h"
#include "gx_frame.h"
#include "host.h"
#include "layar.h"
#include "gpu.h"
#include <execinfo.h>
#include <initializer_list>
#include <map>
#include <pthread.h>
#include <signal.h>
#include <ucontext.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <algorithm>
#include <vector>

extern char g_nanti[100]; extern volatile bool g_muncul;
static pthread_mutex_t g_logLock = PTHREAD_MUTEX_INITIALIZER;
extern "C" void host_log(const char *fmt, ...) {
    pthread_mutex_lock(&g_logLock);
    static const uint64_t awal = host_us();
    printf("%7.2f ", double(host_us() - awal) / 1e6);
    char b[2048];
    va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    puts(b); fflush(stdout);
    if (g_nanti[0] && strstr(b, g_nanti)) g_muncul = true;
    pthread_mutex_unlock(&g_logLock);
}
static void stack_dump(const char *why) {
    void *f[24];
    int n = backtrace(f, 24);
    printf("----- %s: tumpukan panggilan\n", why); fflush(stdout);
    backtrace_symbols_fd(f, n, STDOUT_FILENO);
}
void sim_tumpukan(const char *s) { stack_dump(s); }
static void dump_mem() {   // SIM_DIR/mem.bin: MEM1 lalu MEM2, untuk membaca keadaan game
    const std::string p = mw3_path("mem.bin");
    if (FILE *f = fopen(p.c_str(), "wb")) {
        fwrite(guest_ptr(0x80000000u, 0x1800000), 1, 0x1800000, f);
        fwrite(guest_ptr(0x90000000u, 0x4000000), 1, 0x4000000, f);
        fclose(f);
    }
}
extern "C" void host_guest_halt(void) { stack_dump("berhenti"); fflush(stdout); dump_mem(); _exit(0); }

// ---- suara: pemutar tiruan menghabiskan 32000 sampel per detik; mentahannya ke SIM_SUARA ----
static uint64_t g_audioIn, g_audioStart, g_audioNyaring;
extern "C" void host_audio(const int16_t *lr, int frames) {
    static FILE *f = getenv("SIM_SUARA") ? fopen(getenv("SIM_SUARA"), "wb") : nullptr;
    if (f) fwrite(lr, 4, frames, f);
    for (int i = 0; i < frames * 2; i++) if (lr[i] > 300 || lr[i] < -300) { g_audioNyaring++; break; }
    if (!g_audioStart) g_audioStart = host_us();
    g_audioIn += frames;
}
extern "C" int host_audio_level(void) {
    if (!g_audioStart) return 0;
    const int64_t left = (int64_t)g_audioIn - (int64_t)((host_us() - g_audioStart) * 32 / 1000);
    if (left < 0) { g_audioStart = host_us(); g_audioIn = 0; return 0; }
    return (int)left;
}

// ---- data uji berlubang: files/<nama>.ada berisi rentang (awal akhir) yang sudah dikirim (tools/susun_uji.py) ----
static std::string g_files;
uint32_t sim_baca(const char *path, uint32_t at, uint32_t len) {
    static std::map<std::string, std::vector<std::pair<uint64_t, uint64_t>>> ada;
    if (!ada.count(path)) {
        auto &a = ada[path];
        if (FILE *f = fopen((g_files + path + ".ada").c_str(), "r")) {
            unsigned long long x, y;
            while (fscanf(f, "%llu %llu", &x, &y) == 2) a.push_back({x, y});
            fclose(f);
        }
    }
    bool ok = false;
    for (const auto &r : ada[path]) if (r.first <= at && uint64_t(at) + len <= r.second) { ok = true; break; }
    host_log("[dvd] baca %s offset=0x%X len=0x%X%s", path, at, len, ok ? "" : " KURANG");
    if (ok) return at;
    static FILE *k = fopen(mw3_path("kurang.txt").c_str(), "a");
    if (k) { fprintf(k, "%s %u %u\n", path, at, len); fflush(k); }
    // SIM_GANTI: berkas berisi "path awal akhir sumber": bagian yang belum dikirim dibaca dari aliran lain yang ada
    struct Ganti { std::string p; uint32_t a, b, s, dasar, nanti; };
    static std::vector<Ganti> ganti = [] {
        std::vector<Ganti> g; char q[200]; unsigned a, b, s;
        if (const char *n = getenv("SIM_GANTI")) if (FILE *f = fopen(n, "r")) { while (fscanf(f, "%199s %u %u %u", q, &a, &b, &s) == 4) g.push_back({q, a, b, s, 0, 0}); fclose(f); }
        return g;
    }();
    for (Ganti &g : ganti) if (g.p == path && at >= g.a && at < g.b) {
        if (at != g.nanti) g.dasar = at;
        g.nanti = at + len;
        host_log("[dvd] diganti aliran lain, +0x%X", at - g.dasar);
        return g.s + (at - g.dasar);
    }
    return at;
}

void profil_mulai(); void profil_tulis();   // profil_sim.cpp
// ---- skrip tombol ----
static volatile uint32_t g_tombol;
static volatile float g_stik[2], g_kanan[2];
static pthread_mutex_t g_potretLock = PTHREAD_MUTEX_INITIALIZER;
static std::string g_potret;        // nama berkas yang diminta
static volatile sig_atomic_t g_done;
extern "C" void host_pad_get(HostPad *out) { *out = HostPad{}; out->buttons = g_tombol; out->lx = g_stik[0]; out->ly = g_stik[1]; out->rx = g_kanan[0]; out->ry = g_kanan[1]; }

static uint32_t word(uint32_t a) {
    const uint8_t *p = guest_ptr(a, 4);
    return p && a >= 0x80000000u ? uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3] : 0;
}
static void poke(uint32_t a, uint32_t v) {
    uint8_t *p = const_cast<uint8_t *>(guest_ptr(a, 4));
    if (p) for (int i = 0; i < 4; i++) p[i] = uint8_t(v >> (24 - 8 * i));
}
static uint32_t tombol(const char *s) {
    if (const char *t = strchr(s, '+')) return tombol(std::string(s, t - s).c_str()) | tombol(t + 1);   // "B+L"
    static const struct { const char *n; uint32_t b; } T[] = {{"UP", 1}, {"LEFT", 2}, {"ZR", 4}, {"X", 8}, {"A", 0x10}, {"Y", 0x20}, {"B", 0x40},
        {"ZL", 0x80}, {"R", 0x200}, {"PLUS", 0x400}, {"MINUS", 0x1000}, {"L", 0x2000}, {"DOWN", 0x4000}, {"RIGHT", 0x8000}, {"R3", 0x10000}};
    for (const auto &t : T) if (!strcmp(t.n, s)) return t.b;
    return 0;
}
static void ms(long n) { usleep(useconds_t(n) * 1000); }
static void ketuk(const char *w, long lama, long jeda) { g_tombol = tombol(w); ms(lama); g_tombol = 0; ms(jeda); }
char g_nanti[100]; volatile bool g_muncul;
extern uint64_t g_simGeser, g_simBeku;
static void jeda() {
    const uint64_t t = host_us();
    host_log("[jeda]"); fflush(stdout);
    __atomic_store_n(&g_simBeku, t, __ATOMIC_RELEASE);
    kill(getpid(), SIGSTOP);
    usleep(1000);
    struct timespec n; clock_gettime(CLOCK_MONOTONIC, &n);
    g_simGeser = uint64_t(n.tv_sec) * 1000000 + n.tv_nsec / 1000 - t;
    __atomic_store_n(&g_simBeku, uint64_t(0), __ATOMIC_RELEASE);
}
static volatile long g_segar = 16667;
static void *skrip_thread(void *path) {
    FILE *f = fopen(static_cast<const char *>(path), "r");
    char b[256], w[100];
    while (f && fgets(b, sizeof b, f)) {
        long a = 0, c = 0;
        if (sscanf(b, " press %99s %ld", w, &a) == 2) ketuk(w, a, 60);
        else if (sscanf(b, " wait %ld", &a) == 1) ms(a);
        else if (float x, y; sscanf(b, " stik %f %f %ld", &x, &y, &a) == 3) { g_stik[0] = x; g_stik[1] = y; ms(a); g_stik[0] = g_stik[1] = 0; }
        else if (sscanf(b, " tahan %99s", w) == 1) g_tombol = tombol(w);   // sampai press/tahan berikutnya
        else if (float x, y; sscanf(b, " kanan %f %f", &x, &y) == 2) { g_kanan[0] = x; g_kanan[1] = y; }
        else if (float x, y; sscanf(b, " arah %f %f", &x, &y) == 2) { g_stik[0] = x; g_stik[1] = y; }
        else if (sscanf(b, " poke %lx %lx", &a, &c) == 2) poke(uint32_t(a), uint32_t(c));
        else if (sscanf(b, " potret %99s", w) == 1) {
            pthread_mutex_lock(&g_potretLock); g_potret = w; pthread_mutex_unlock(&g_potretLock);
            for (int i = 0; i < 600; i++) {
                ms(50);
                pthread_mutex_lock(&g_potretLock); const bool beres = g_potret.empty(); pthread_mutex_unlock(&g_potretLock);
                if (beres) break;
            }
        } else if (sscanf(b, " segar %ld", &a) == 1) { g_segar = a; host_log("[segar] %ld", a);
        } else if (strstr(b, "dump")) { dump_mem(); host_log("[skrip] dump"); }
        else if (!strncmp(b, "jeda", 4)) jeda();
        else if (sscanf(b, " tunggu %99[^\n]", w) == 1) { strcpy(g_nanti, w); g_muncul = false; for (int i = 0; i < 3000 && !g_muncul; i++) ms(20); g_nanti[0] = 0; }
        else if (strstr(b, "quit")) { g_done = 1; break; }
    }
    if (f) fclose(f);
    return nullptr;
}

extern pthread_t g_fiberRunning;
static void on_crash(int sig, siginfo_t *si, void *uc) {
    signal(sig, SIG_DFL);
    extern uint8_t *g_mw3BlokDasar;
    printf("[crash] sinyal %d alamat game 0x%llX\n", sig, (unsigned long long)((uint8_t *)si->si_addr - g_mw3BlokDasar));
    for (int i = 0; i < 16; i++) printf("%llx ", (unsigned long long)((ucontext_t *)uc)->uc_mcontext.gregs[i]);
    putchar('\n');
    stack_dump("crash");
    guest_status();
    _exit(0);
}
static void on_sample(int) { stack_dump("posisi sekarang"); }
static void *guest_thread(void *) {
    static char alt[1 << 17];
    stack_t ss{}; ss.ss_sp = alt; ss.ss_size = sizeof alt; sigaltstack(&ss, nullptr);
    guest_run();
    g_done = 1;
    return nullptr;
}

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "pakai: sim <main.dol> <detik> <fst.bin> <folder files> [skrip]\n"); return 2; }
    const int seconds = atoi(argv[2]);
    void *warm[1]; backtrace(warm, 1);   // muat libgcc sebelum dipakai di signal handler
    struct sigaction sa{};
    sa.sa_sigaction = on_crash; sa.sa_flags = SA_ONSTACK | SA_SIGINFO;
    for (int s : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT}) sigaction(s, &sa, nullptr);
    sa.sa_handler = on_sample; sa.sa_flags = SA_ONSTACK | SA_RESTART;
    sigaction(SIGUSR1, &sa, nullptr);
    gx_reset();
    config();
    g_files = argv[4];
    if (guest_load_dol(argv[1]) != 0 || guest_load_fst(argv[3], argv[4]) != 0) return 1;
    const bool gambar = layar_init(getenv("SIM_SKALA") ? atoi(getenv("SIM_SKALA")) : 1);
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256u << 20);
    pthread_t t, s;
    if (pthread_create(&t, &at, guest_thread, nullptr)) { perror("thread"); return 1; }
    if (argc > 5) pthread_create(&s, nullptr, skrip_thread, argv[5]);
    const uint64_t mulai = host_us();
    uint64_t lapor = mulai + 10000000;
    uint32_t frame = 0, dilukis = 0, sisa = 0;
    GxFrame fr;
    const double profilMulai = getenv("SIM_PROFIL") ? atof(getenv("SIM_PROFIL")) : -1;   // detik mulai mengambil sampel
    bool profil = false;
    while (!g_done && host_us() - mulai < uint64_t(seconds) * 1000000) {
        if (!profil && profilMulai >= 0 && host_us() - mulai > profilMulai * 1e6) { profil = true; profil_mulai(); }
        if (host_us() >= lapor) {
            host_log("[sim] frame=%u dilukis=%u suara_nyaring=%llu", frame, dilukis, (unsigned long long)g_audioNyaring);
            gpu_catat_berat();
            guest_status();
            pthread_kill(g_fiberRunning ? g_fiberRunning : t, SIGUSR1);
            lapor += 10000000;
            static uint32_t diam;
            const uint32_t retrace = word(kRetraceCount);
            static uint32_t lalu;
            diam = retrace == lalu ? diam + 1 : 0;
            lalu = retrace;
            if (diam >= 3) { host_log("[sim] macet, dihentikan"); usleep(300000); break; }
        }
        // layar Switch 60 Hz: paling banyak satu frame tiap penyegaran, selebihnya game tertahan (SIM_BEBAS=1: secepatnya;
        // perintah skrip "segar <mikrodetik>": jarak lain, meniru GPU yang lebih lambat)
        const uint64_t jarak = g_segar;
        static const bool bebas = getenv("SIM_BEBAS");
        static uint64_t segar;
        const uint64_t kini = host_us();
        if (!bebas && kini < segar) { usleep(useconds_t(std::min<uint64_t>(segar - kini, 1000))); continue; }
        if (!gx_take_frame(fr)) { usleep(1000); continue; }
        segar = std::max(segar + jarak, host_us());
        frame++;
        if (gambar) { gpu_catat_shader(fr); if (frame % 300 == 0) gpu_simpan_shader(); }
        pthread_mutex_lock(&g_potretLock); const std::string nama = g_potret; pthread_mutex_unlock(&g_potretLock);
        // SIM_RINGKAS=1: satu baris tiap frame, untuk mencari kedip (frame kosong atau berselang-seling)
        static const bool ringkas = getenv("SIM_RINGKAS");
        if (ringkas) {
            unsigned n[4]{}; const GxPerintah *t = nullptr;
            for (const GxPerintah &p : fr.perintah) { n[p.jenis == GX_GAMBAR ? 0 : p.jenis == GX_SALIN ? 1 : p.jenis == GX_HAPUS ? 2 : 3]++; if (p.jenis == GX_TAMPIL) t = &p; }
            printf("F %u %.3f gambar=%u salin=%u hapus=%u tampil=%u %d,%d,%d,%d\n", frame, (host_us() - mulai) / 1e6, n[0], n[1], n[2], n[3], t ? t->asal[0] : -1, t ? t->asal[1] : -1, t ? t->asal[2] : -1, t ? t->asal[3] : -1);
        }
        // SIM_DERET=n: sesudah tiap potret, n frame berikutnya juga dipotret (d00.ppm dst.)
        static const int deret = getenv("SIM_DERET") ? atoi(getenv("SIM_DERET")) : 0;
        static int ke = 1 << 30;
        if (nama.empty() && ke < deret) {
            char d[32]; snprintf(d, sizeof d, "d%02d.ppm", ke++);
            layar_gambar(&fr, mw3_path(d).c_str());
            continue;
        }
        // hanya melukis menjelang potret: 12 frame dulu agar salinan EFB terisi
        if (nama.empty()) { sisa = 0; if (!getenv("SIM_LUKIS")) continue; }
        else if (!sisa) sisa = 13;
        const bool ambil = !nama.empty() && --sisa == 0;
        dilukis++;
        if (ambil && getenv("SIM_DAFTAR")) {   // daftar perintah gambar frame potret; SIM_HENTI=n: lihat di bawah
            int k = 0;
            for (const GxPerintah &p : fr.perintah) {
                if (p.jenis == GX_GAMBAR) {
                    std::string t;
                    for (const GxBind &b : p.ikat) if (b.salinan) t += " S" + std::to_string(b.salinan); else if (b.tex) { char q[40]; snprintf(q, sizeof q, " %dx%d/%u", b.tex->w, b.tex->h, b.tex->format); t += q; }
                    printf("  %d gambar pipa=%u n=%u gunting=%d,%d,%d,%d campur=%X dalam=%X%s\n", k, p.pipa, p.jumlah, p.gunting[0], p.gunting[1], p.gunting[2], p.gunting[3], fr.pipa[p.pipa].campur, fr.pipa[p.pipa].dalam, t.c_str());
                } else printf("  %d %s kunci=%u format=%u asal=%d,%d,%d,%d ke %dx%d warna=%08X bagian=%u\n", k, p.jenis == GX_SALIN ? "SALIN" : p.jenis == GX_HAPUS ? "HAPUS" : "TAMPIL", p.kunci, p.format, p.asal[0], p.asal[1], p.asal[2], p.asal[3], p.w, p.h, p.warna, p.bagian);
                k++;
            }
            if (const char *h = getenv("SIM_REG")) {   // isi blok register gambar ke-n (n,n,...)
                for (const char *q = h; q; q = strchr(q, ',') ? strchr(q, ',') + 1 : nullptr) {
                    const GxPerintah &p = fr.perintah[atoi(q)];
                    printf("REG %d pipa=%u indeks=%u jumlah=%u tekstur:", atoi(q), p.pipa, p.indeks, p.jumlah);
                    for (const GxBind &b : p.ikat) printf(" %llu/%u/%08X", b.tex ? (unsigned long long)b.tex->id : 0, b.salinan, b.sampler);
                    printf("\n  spek:"); for (int i = 0; i < GX_SPEK; i++) printf(" %x", fr.pipa[p.pipa].spek[i]);
                    printf("\n  xf:"); for (int i = 0; i < 64; i++) printf(" %08x", ((const uint32_t *)(fr.reg.data() + p.xf))[i]);
                    printf("\n  tev:"); for (int i = 0; i < 64; i++) printf(" %08x", ((const uint32_t *)(fr.reg.data() + p.tev))[i]);
                    printf("\n  vertex:"); for (uint32_t i = 0; i < fr.pipa[p.pipa].stride; i++) printf(" %08x", ((const uint32_t *)(fr.vertex.data() + p.vertex))[i]);
                    printf("\n");
                }
            }
            if (const char *h = getenv("SIM_HENTI"))   // potret tambahan dengan n perintah pertama saja (n,n,...), dari frame yang sama
                for (const char *q = h; q; q = strchr(q, ',') ? strchr(q, ',') + 1 : nullptr) {
                    GxFrame b = fr;
                    b.perintah.resize(std::min<size_t>(atoi(q), fr.perintah.size()));
                    for (const GxPerintah &p : fr.perintah) if (p.jenis == GX_TAMPIL) { b.perintah.push_back(p); break; }
                    layar_gambar(&b, nullptr);
                    layar_gambar(&b, mw3_path(("henti" + std::to_string(atoi(q)) + ".ppm").c_str()).c_str());
                }
        }
        const bool ok = gambar && layar_gambar(&fr, ambil ? mw3_path(nama.c_str()).c_str() : nullptr);
        if (ambil) {
            size_t n = 0;
            for (const GxPerintah &p : fr.perintah) n += p.jenis == GX_GAMBAR;
            host_log("[potret] %s %s: %zu gambar, %zu vertex byte, %zu register byte, %zu pipeline", nama.c_str(), ok ? "ok" : "GAGAL", n, fr.vertex.size(), fr.reg.size(), fr.pipa.size());
            ke = 0;
            pthread_mutex_lock(&g_potretLock); g_potret.clear(); pthread_mutex_unlock(&g_potretLock);
        }
    }
    if (profil) profil_tulis();
    guest_status();
    host_log("SIMULASI selesai: %u frame, %u dilukis", frame, dilukis);
    fflush(stdout);
    _exit(0);
}
