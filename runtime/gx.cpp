// Grafis: mengurai aliran perintah GX (FIFO) milik game menjadi daftar perintah per frame (gx_draw.inc, gx_tex.inc),
// yang digambar GPU lewat gpu.cpp.
#include "config.h"
#include "host.h"
#include "shader_gx.h"
#include <map>
#include <unordered_map>
#include <algorithm>
#ifdef __ARM_FEATURE_CRC32
#include <arm_acle.h>
#endif
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#include <chrono>
#include <deque>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <vector>
#ifdef __SWITCH__
// dua panggilan libnx saja; <switch.h> penuh tidak perlu di sini
volatile uint32_t g_gxHandle;
extern "C" uint32_t threadGetCurHandle(void);
extern "C" uint32_t svcSetThreadCoreMask(uint32_t handle, int32_t core, uint32_t mask);
extern "C" uint32_t svcSetThreadPriority(uint32_t handle, uint32_t priority);
#endif

uint64_t g_perf[PERF_N];
uint8_t *g_kolamGpu;
#ifndef __SWITCH__
uint64_t g_simGeser, g_simBeku;    // simulasi dijeda: jam berhenti (perintah skrip "jeda")
#endif
extern "C" uint64_t host_us(void) {
#ifndef __SWITCH__
    if (const uint64_t b = __atomic_load_n(&g_simBeku, __ATOMIC_ACQUIRE)) return b;
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() - g_simGeser;
#endif
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

uint8_t g_gxTampung[GX_TAMPUNG];
uint32_t g_gxIsi;
namespace {
uint8_t (&staging)[GX_TAMPUNG] = g_gxTampung;
uint32_t &staged = g_gxIsi;
std::vector<uint8_t> buf;
GxStats st{};
uint32_t vcd_lo, vcd_hi, vat_a[8], vat_b[8], vat_c[8];
uint32_t bpreg[256], bp_mask = 0xFFFFFF;
int dl_depth;
// naik setiap kali register yang menentukan susunan/proyeksi vertex berubah, agar hasil hitungannya bisa dipakai ulang
uint32_t g_susunan = 1;

uint32_t be16(const uint8_t *p) { return (uint32_t(p[0]) << 8) | p[1]; }
uint32_t be32(const uint8_t *p) { return (be16(p) << 16) | be16(p + 2); }

uint32_t comp_bytes(uint32_t fmt) { return fmt <= 1 ? 1 : fmt <= 3 ? 2 : 4; }   // u8,s8,u16,s16,f32
uint32_t color_bytes(uint32_t fmt) { static const uint8_t n[8] = {2, 3, 4, 2, 3, 4, 4, 4}; return n[fmt & 7]; }
// VCD: 0 = tidak ada, 1 = langsung, 2 = indeks 8 bit, 3 = indeks 16 bit
uint32_t attr(uint32_t mode, uint32_t direct) { return mode == 0 ? 0 : mode == 1 ? direct : mode == 2 ? 1 : 2; }

uint32_t vertex_size(uint32_t f) {
    uint32_t n = 0, a = vat_a[f], b = vat_b[f], c = vat_c[f];
    for (int i = 0; i < 9; i++) n += (vcd_lo >> i) & 1;                          // indeks matriks
    n += attr((vcd_lo >> 9) & 3, comp_bytes((a >> 1) & 7) * ((a & 1) ? 3 : 2));  // posisi
    uint32_t nm = (vcd_lo >> 11) & 3, nbt = (a >> 9) & 1;
    if (nm == 1) n += comp_bytes((a >> 10) & 7) * (nbt ? 9 : 3);
    else if (nm) n += (nm == 2 ? 1 : 2) * ((nbt && (a >> 31)) ? 3 : 1);
    n += attr((vcd_lo >> 13) & 3, color_bytes((a >> 14) & 7));
    n += attr((vcd_lo >> 15) & 3, color_bytes((a >> 18) & 7));
    const uint32_t cnt[8] = {(a >> 21) & 1, b & 1, (b >> 9) & 1, (b >> 18) & 1, (b >> 27) & 1, (c >> 5) & 1, (c >> 14) & 1, (c >> 23) & 1};
    const uint32_t fmt[8] = {(a >> 22) & 7, (b >> 1) & 7, (b >> 10) & 7, (b >> 19) & 7, (b >> 28) & 7, (c >> 6) & 7, (c >> 15) & 7, (c >> 24) & 7};
    for (int i = 0; i < 8; i++) n += attr((vcd_hi >> (2 * i)) & 3, comp_bytes(fmt[i]) * (cnt[i] ? 2 : 1));
    return n;
}

uint32_t vertex_size_cepat(uint32_t f) {
    static uint32_t ukuran[8], versi[8];
    if (versi[f] != g_susunan) { versi[f] = g_susunan; ukuran[f] = vertex_size(f); }
    return ukuran[f];
}

// Rincian kerja pengurai untuk satu frame, dicatat bila frame itu terlambat (terbitkan di gx_draw.inc)
struct Lonjak { uint64_t mulai, urai, tekstur, model, tunggu_game; uint32_t n_tekstur, n_model, byte; } g_lonjak;

#include "gx_tex.inc"
#include "gx_draw.inc"

pthread_mutex_t tok_lock = PTHREAD_MUTEX_INITIALIZER;
uint32_t tok_nilai;
std::deque<uint32_t> tok_antre;

void bp(uint32_t v) {
    uint32_t reg = v >> 24, data = v & 0xFFFFFF;
    if (reg == 0x47 || reg == 0x48) {
        pthread_mutex_lock(&tok_lock);
        if (reg == 0x47) tok_nilai = data & 0xFFFF;                         // PE_TOKEN
        else { tok_nilai = data & 0xFFFF; if (tok_antre.size() < 4096) tok_antre.push_back(data & 0xFFFF); }   // PE_TOKEN_INT
        pthread_mutex_unlock(&tok_lock);
        return;
    }
    st.bp_loads++;
    if (reg == 0xFE) { bp_mask = data; return; }
    data = (bpreg[reg] & ~bp_mask) | (data & bp_mask);
    bp_mask = 0xFFFFFF;
    if ((reg & 0xF8) == 0xE0) { bpreg[reg] = data; tev_register(reg & 7, data); return; }   // warna dan konstanta berbagi alamat
    if (reg == 0x52) { bpreg[reg] = data; st.frames += data >> 14 & 1; salin_efb(data); return; }
    if (reg == 0x65) { bpreg[reg] = data; load_tlut(data); ubah_bp = true; return; }
    if (bpreg[reg] == data) return;
    bpreg[reg] = data;
    ubah_bp = true;
    if (reg == 0x59) { ubah_xf = ubah_xfreg = true; kotor_xf |= 1u << 31; }   // letak EFB ikut di viewport
}

size_t run(const uint8_t *p, size_t len);

// Panjang satu perintah yang sudah lengkap lalu dijalankan; 0 = data belum cukup.
size_t one(const uint8_t *p, size_t len) {
    uint8_t op = p[0];
    if (op == 0x00) return 1;
    if (op == 0x48) { g_masa++; return 1; }     // data vertex di memori berubah
    if (op == 0x08) {
        if (len < 6) return 0;
        uint8_t r = p[1]; uint32_t v = be32(p + 2);
        st.cp_loads++;
        // susunan vertex; indeks matriks (0x30/0x40) juga dikirim lewat XF
        uint32_t *ke = r >= 0xA0 && r < 0xB0 ? &arr_base[r - 0xA0] : r >= 0xB0 && r < 0xC0 ? &arr_stride[r - 0xB0] : r == 0x50 ? &vcd_lo : r == 0x60 ? &vcd_hi
                     : r >= 0x70 && r < 0x78 ? &vat_a[r - 0x70] : r >= 0x80 && r < 0x88 ? &vat_b[r - 0x80] : r >= 0x90 && r < 0x98 ? &vat_c[r - 0x90] : nullptr;
        if (r >= 0xB0) v &= 0xFF;
        if (ke && *ke != v) { *ke = v; g_susunan++; }
        return 6;
    }
    if (op == 0x10) {
        if (len < 5) return 0;
        size_t n = 5 + 4 * ((be16(p + 1) & 0xF) + 1);
        if (len < n) return 0;
        st.xf_loads++;
        const uint32_t at = be16(p + 3);
        for (uint32_t i = 0; i < (n - 5) / 4; i++) xf_write(at + i, be32(p + 5 + 4 * i));
        return n;
    }
    if (op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38) {
        if (len < 5) return 0;
        xf_indexed(12 + (op - 0x20) / 8, be32(p + 1));
        return 5;
    }
    if (op == 0x40) {
        if (len < 9) return 0;
        uint32_t addr = be32(p + 1), size = be32(p + 5);
        st.display_lists++;
        const uint8_t *dl = guest_ptr(0x80000000u | (addr & 0x1FFFFFFF), size);
        if (!dl || dl_depth > 0) st.errors++;
        else { dl_depth++; run(dl, size); dl_depth--; }
        return 9;
    }
    if (op == 0x61) { if (len < 5) return 0; bp(be32(p + 1)); return 5; }
    if (op >= 0x80 && op < 0xC0) {
        if (len < 3) return 0;
        if (const size_t n = deret(p, len)) return n;
        uint32_t count = be16(p + 1);
        const uint32_t vsize = vertex_size_cepat(op & 7);
        size_t n = 3 + size_t(count) * vsize;
        if (len < n) return 0;
        st.draws++; st.vertices += count;
        draw(op, p + 3, count, vsize);
        return n;
    }
    if (st.errors++ < 20) host_log("[gx] opcode tidak dikenal 0x%02X", op);
    return 1;
}

size_t run(const uint8_t *p, size_t len) {
    size_t at = 0;
    while (at < len) { size_t n = one(p + at, len - at); if (!n) break; at += n; }
    return at;
}

// ---- antrean ke thread pengurai ----
// Thread game hanya menampung byte FIFO; penguraian (vertex, tekstur) dikerjakan di inti CPU lain.
constexpr size_t CHUNK = GX_TAMPUNG, QUEUE_MAX = 4u << 20;
pthread_mutex_t q_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t q_work = PTHREAD_COND_INITIALIZER, q_done = PTHREAD_COND_INITIALIZER;
std::deque<std::vector<uint8_t>> queue;
size_t q_bytes;
uint64_t q_sent, q_finished, g_urai;
// Penampung byte FIFO, hanya disentuh thread game yang sedang memegang giliran. Larik biasa karena diisi jutaan
// kali per detik dengan 1-4 byte; vector::insert jauh lebih mahal.
bool worker_up;

void parse(const std::vector<uint8_t> &chunk) {
    buf.insert(buf.end(), chunk.begin(), chunk.end());
    size_t used = run(buf.data(), buf.size());
    if (used) { if (used == buf.size()) buf.clear(); else buf.erase(buf.begin(), buf.begin() + used); }
    if (buf.size() > (4u << 20)) { st.errors++; buf.clear(); }   // aliran tidak sinkron
}

void *worker(void *) {
#ifdef __SWITCH__
    g_gxHandle = threadGetCurHandle();   // untuk profil
    svcSetThreadCoreMask(0xFFFF8000u /* thread ini */, 2, 1u << 2);
    svcSetThreadPriority(0xFFFF8000u /* thread ini */, 0x2C);
#endif
    for (;;) {
        pthread_mutex_lock(&q_lock);
        while (queue.empty()) pthread_cond_wait(&q_work, &q_lock);
        std::vector<uint8_t> chunk = std::move(queue.front());
        queue.pop_front();
        pthread_mutex_unlock(&q_lock);
        const uint64_t t0 = host_us();
        g_lonjak.mulai = t0;
        g_lonjak.byte += uint32_t(chunk.size());
        parse(chunk);
        const uint64_t t1 = host_us();
        g_lonjak.urai += t1 - g_lonjak.mulai;
        g_perf[PERF_DRAW] += t1 - t0;
        pthread_mutex_lock(&q_lock);
        q_bytes -= chunk.size();
        __atomic_add_fetch(&g_urai, chunk.size(), __ATOMIC_RELEASE);
        q_finished++;
        pthread_cond_broadcast(&q_done);
        pthread_mutex_unlock(&q_lock);
    }
    return nullptr;
}

void start_worker() {
    worker_up = true;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 1u << 20);
    pthread_t t;
    if (pthread_create(&t, &at, worker, nullptr)) { host_log("[gx] gagal membuat thread pengurai"); host_guest_halt(); }
    pthread_attr_destroy(&at);
    host_log("[gx] pengurai di thread sendiri");
}

// Perekaman display list (GXBeginDisplayList): byte FIFO masuk ke memori game, bukan ke pengurai
bool g_rekam;
std::vector<uint8_t> g_rekaman;

void submit() {
    if (!staged) return;
    if (g_rekam) { g_rekaman.insert(g_rekaman.end(), staging, staging + staged); staged = 0; return; }
    if (!worker_up) start_worker();
    std::vector<uint8_t> chunk(staging, staging + staged);
    st.bytes += staged;
    staged = 0;
    pthread_mutex_lock(&q_lock);
    while (q_bytes > QUEUE_MAX) pthread_cond_wait(&q_done, &q_lock);
    q_bytes += chunk.size();
    queue.push_back(std::move(chunk));
    q_sent++;
    pthread_cond_signal(&q_work);
    pthread_mutex_unlock(&q_lock);
}

void wait_finished(uint64_t n) {
    pthread_mutex_lock(&q_lock);
    while (q_finished < n) pthread_cond_wait(&q_done, &q_lock);
    pthread_mutex_unlock(&q_lock);
}
}  // namespace

extern "C" void gx_write(const uint8_t *data, uint32_t len) {
    if (len < CHUNK - staged) {   // hampir selalu: 1, 2, atau 4 byte
        uint8_t *tujuan = staging + staged;
        if (len == 4) memcpy(tujuan, data, 4);
        else if (len == 2) memcpy(tujuan, data, 2);
        else if (len == 1) *tujuan = *data;
        else memcpy(tujuan, data, len);
        staged += len;
        return;
    }
    while (len) {
        const uint32_t muat = uint32_t(std::min<size_t>(len, CHUNK - staged));
        memcpy(staging + staged, data, muat);
        staged += muat; data += muat; len -= muat;
        if (staged == CHUNK) submit();
    }
}
extern "C" void gx_flush(void) { submit(); }
extern "C" void gx_rekam_mulai(void) { submit(); g_rekaman.clear(); g_rekam = true; }
extern "C" uint32_t gx_rekam_selesai(uint32_t ke, uint32_t muat) {   // panjang rata 32 byte, 0 = tidak muat
    submit();
    g_rekam = false;
    while (g_rekaman.size() & 31) g_rekaman.push_back(0);
    const uint32_t n = uint32_t(g_rekaman.size());
    uint8_t *p = n <= muat ? const_cast<uint8_t *>(guest_ptr(ke, n)) : nullptr;
    if (!p) { host_log("[gx] display list %u byte tidak muat di 0x%08X (%u)", n, ke, muat); return 0; }
    memcpy(p, g_rekaman.data(), n);
    return n;
}
static uint32_t g_nomor;
static uint64_t g_kirimNomor[256];
extern "C" uint32_t gx_nomor_baru(void) {
    submit();
    g_nomor = (g_nomor + 1) & 0xFFFFFF;
    g_kirimNomor[g_nomor & 255] = q_sent;
    return g_nomor;
}
extern "C" uint32_t gx_nomor_kini(void) { return g_nomor; }
extern "C" int gx_nomor_selesai(uint32_t nomor) {
    pthread_mutex_lock(&q_lock);
    const bool ya = q_finished >= g_kirimNomor[nomor & 255];
    pthread_mutex_unlock(&q_lock);
    return ya;
}
// GXDrawDone: game menunggu di sini lalu memakai ulang matriks dan vertex frame ini, jadi pengurai harus selesai.
// Menunggu paling lama `us`, supaya pemanggil bisa melayani detak layar dan suara di sela-selanya.
extern "C" uint64_t gx_kirim(void) { submit(); return q_sent; }
extern "C" int gx_tunggu(uint64_t nomor, uint32_t us) {
    const uint64_t t0 = host_us();
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += long(us) * 1000;
    if (t.tv_nsec >= 1000000000) { t.tv_nsec -= 1000000000; t.tv_sec++; }
    pthread_mutex_lock(&q_lock);
    while (q_finished < nomor && pthread_cond_timedwait(&q_done, &q_lock, &t) == 0) {}
    const bool ya = q_finished >= nomor;
    pthread_mutex_unlock(&q_lock);
    g_perf[PERF_GXWAIT] += host_us() - t0;
    return ya;
}
extern "C" uint64_t gx_byte_tulis(void) { return st.bytes + (g_rekam ? 0 : staged); }
extern "C" uint64_t gx_byte_urai(void) { return __atomic_load_n(&g_urai, __ATOMIC_ACQUIRE); }
extern "C" uint32_t gx_token(void) { pthread_mutex_lock(&tok_lock); const uint32_t n = tok_nilai; pthread_mutex_unlock(&tok_lock); return n; }
extern "C" int gx_token_ambil(uint32_t *nilai) {
    pthread_mutex_lock(&tok_lock);
    const bool ada = !tok_antre.empty();
    if (ada) { *nilai = tok_antre.front(); tok_antre.pop_front(); }
    pthread_mutex_unlock(&tok_lock);
    return ada;
}
extern "C" int gx_token_menunggu(void) { pthread_mutex_lock(&q_lock); const bool ya = q_finished < q_sent; pthread_mutex_unlock(&q_lock); return ya; }
extern "C" void gx_get_stats(GxStats *out) { *out = st; }
extern "C" uint64_t gx_tunggu_layar(void) { return g_tunggu_layar; }
bool gx_take_frame(GxFrame &out) {
    pthread_mutex_lock(&front_lock);
    const bool fresh = g_has_ready;
    if (fresh) { std::swap(out, g_ready); g_has_ready = false; pthread_cond_signal(&front_cond); }
    pthread_mutex_unlock(&front_lock);
    return fresh;
}
extern "C" void gx_reset(void) {
    buf.clear(); st = GxStats{}; vcd_lo = vcd_hi = 0; dl_depth = 0;
    memset(vat_a, 0, sizeof vat_a); memset(vat_b, 0, sizeof vat_b); memset(vat_c, 0, sizeof vat_c);
    draw_reset();
    kotor_xf = ~0u;
}
