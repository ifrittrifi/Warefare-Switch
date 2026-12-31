// Memori guest: MEM1 24 MB, MEM2 64 MB, locked cache 16 KB. Akses ke MEM1/MEM2 memakai jalur cepat
// kode hasil rekompilasi (tabel bias per 1 MB); sisanya lewat jalur "Slow" di sini.
// Tulisan ke 0xCC008000 diteruskan ke pengurai GX.
#include "guest_abi/memory_access.h"
#include "guest_abi/exec_guard.h"
#include "alamat.h"
#include "host.h"
#include <cstdio>
#include <cstring>

#ifndef __SWITCH__
void sim_tumpukan(const char *);   // sim/host.cpp
#endif
#ifdef __SWITCH__
#include <malloc.h>
#else
#include <sys/mman.h>
#endif
// MEM1 dan MEM2 di satu blok host dengan jarak yang sama seperti di Wii, sehingga alamat host = dasar + alamat game
// (tools/patch_wc.py). Celah di antaranya tidak dipakai.
constexpr uint32_t MEM1_N = 0x01800000, MEM2_N = 0x04000000, BLOK_N = 0x10000000 + MEM2_N;
uint8_t *g_mw3BlokDasar;   // = blok - 0x80000000; disalin ke register x28 di awal tiap thread game (guest.cpp)
#ifndef __SWITCH__
uint8_t *g_mw3Dasar;
#endif
namespace RecompMod { std::atomic<uint8_t> g_executableWriteGuardPages[kExecutableWriteGuardPageCount]{}; }

namespace {
uint8_t *mem1, *mem2;
// Locked cache ditaruh di celah blok pada alamat game 0x8F000000. Kode modul memakai alamat itu langsung (tools/susun_panggilan.py) sehingga
// pengulit model lewat jalur cepat; 0xE0000000 tetap menunjuk isi yang sama untuk kode SDK.
constexpr uint32_t LC_N = 0x4000, LC_ALAMAT = 0x8F000000;
uint8_t *lcache;
uint64_t mmio_reads, mmio_writes, bad;
uint32_t last_mmio, idle_reads;

// isi tabel bias: alamat host = (bias - 1) + alamat guest. Halaman terakhir tiap wilayah dibiarkan nol
// karena akses di ujungnya bisa melewati batas; wilayah itu tetap lewat jalur "Slow" yang memeriksa
void map_fast(uint32_t base, uint8_t *host, uint32_t size) {
    for (uint32_t off = 0; off + MemoryInline::kPageSize < size; off += MemoryInline::kPageSize) {
        const uint32_t page = (base + off) >> MemoryInline::kPageShift;
        const uintptr_t bias = reinterpret_cast<uintptr_t>(host) - base + 1;
        MemoryInline::g_fullPageBias[page] = bias;
        MemoryInline::g_fullReadablePageBias[page] = bias;
        MemoryInline::g_fullWritablePageBias[page] = bias;
    }
}
uint8_t *ptr(uint32_t a, uint32_t len) {
    if (a >= 0xE0000000u) return (a - 0xE0000000u) + uint64_t(len) <= LC_N ? lcache + (a - 0xE0000000u) : nullptr;
    if (a - LC_ALAMAT < LC_N) return a - LC_ALAMAT + uint64_t(len) <= LC_N ? lcache + (a - LC_ALAMAT) : nullptr;
    uint32_t seg = a >> 28, off = a & 0x0FFFFFFF;
    if ((seg == 0x0 || seg == 0x8 || seg == 0xC) && off + uint64_t(len) <= MEM1_N) return mem1 + off;
    if ((seg == 0x1 || seg == 0x9 || seg == 0xD) && off + uint64_t(len) <= MEM2_N) return mem2 + off;
    return nullptr;
}
void bad_access(const char *what, uint32_t a) {
#ifndef __SWITCH__
    if (bad < 3) sim_tumpukan(what);
#else
    if (bad < 2) guest_jejak();
#endif
    if (bad < 50) host_log("[mem] %s di luar RAM: 0x%08X", what, a);
    if (++bad > 100000) { host_log("[mem] terlalu banyak akses salah, berhenti"); host_guest_halt(); }
}
template <class T> T swap(T v) {
    if constexpr (sizeof(T) == 2) return __builtin_bswap16(v);
    else if constexpr (sizeof(T) == 4) return __builtin_bswap32(v);
    else if constexpr (sizeof(T) == 8) return __builtin_bswap64(v);
    else return v;
}
// Penunjuk FIFO GPU (PI 0xCC00300C.. dan CP 0xCC000000..). Data FIFO sendiri tidak ditulis ke RAM; yang ditiru hanya posisinya,
// karena game membandingkan penunjuk tulis dan baca untuk tahu apakah GPU sudah selesai.
uint32_t fifo_awal, fifo_akhir, fifo_titik;    // PI: awal, ujung (inklusif 32 byte), posisi tulis terakhir yang dipasang game
uint64_t fifo_sejak;                           // jumlah byte saat posisi itu dipasang
// Titik henti GPU (GXEnableBreakPt, CP_CR bit 1). Pemuat memasangnya sesudah menggambar, lalu menunggu CP_SR bit 4 tanda gambarnya
// selesai; tanpa itu ia mengira GPU macet, mereset grafis dan mengosongkan layar terus-menerus (layar berkedip).
uint32_t cp_cr;
uint64_t henti_byte;                           // posisi tulis saat titik henti dinyalakan
uint32_t fifo_pos(uint64_t byte) {
    const uint32_t besar = fifo_akhir >= fifo_awal && fifo_akhir ? fifo_akhir - fifo_awal + 32 : 0;
    if (!besar) return 0;
    const int64_t maju = int64_t(byte / 32 * 32) - int64_t(fifo_sejak / 32 * 32) + int64_t(fifo_titik - fifo_awal);
    return fifo_awal + uint32_t(((maju % besar) + besar) % besar);
}
bool fifo_baca(uint32_t a, uint32_t &v) {
    if (a == 0xCC00300Cu) { v = fifo_awal; return true; }
    if (a == 0xCC003010u) { v = fifo_akhir; return true; }
    if (a == 0xCC003014u) { v = fifo_pos(gx_byte_tulis()); return true; }
    if (a < 0xCC000000u || a > 0xCC00003Eu) return false;
    gx_flush();
    const uint64_t tulis = gx_byte_tulis(), urai = gx_byte_urai();
    switch (a & 0xFF) {
        case 0x00: v = (tulis == urai ? 0x0C : 0) | (cp_cr & 2 && urai >= henti_byte ? 0x10 : 0); return true;   // CP_SR: menganggur, titik henti
        case 0x02: v = cp_cr; return true;
        case 0x30: v = uint32_t(tulis - urai) & 0xFFE0; return true;               // jarak tulis-baca
        case 0x32: v = uint32_t(tulis - urai) >> 16; return true;
        case 0x34: v = fifo_pos(tulis) & 0xFFFF; return true;
        case 0x36: v = fifo_pos(tulis) >> 16; return true;
        case 0x38: v = fifo_pos(urai) & 0xFFFF; return true;
        case 0x3A: v = fifo_pos(urai) >> 16; return true;
    }
    return false;
}
template <class T> T rd(uint32_t a) {
    if (uint8_t *p = ptr(a, sizeof(T))) {
        T v;
        std::memcpy(&v, p, sizeof(T));
        // loop idle penjadwal: RunQueueBits dibaca terus dan tetap nol
        if (sizeof(T) == 4 && a == kRunQueueBits && !v) {
            if (++idle_reads > 64) { idle_reads = 0; guest_idle_tick(); std::memcpy(&v, p, sizeof(T)); }
        } else
            idle_reads = 0;
        return swap(v);
    }
    if (MemoryInline::IsMmioAddress(a)) {
        if (a == 0xCC00100Eu) { gx_flush(); return static_cast<T>(gx_token() & 0xFFFF); }   // PE_TOKEN
        if (uint32_t v; fifo_baca(a, v)) return static_cast<T>(v);
        last_mmio = a;
        if (mmio_reads++ < 200) host_log("[mmio] baca 0x%08X", a);
        return 0;
    }
    bad_access("baca", a);
    return 0;
}
template <class T> void wr(uint32_t a, T v) {
    T be = swap(v);
    if (a == 0xCC008000u) { gx_tulis(be); return; }
    if (uint8_t *p = ptr(a, sizeof(T))) { std::memcpy(p, &be, sizeof(T)); return; }
    if (MemoryInline::IsGpuFifoAddress(a)) { gx_write(reinterpret_cast<const uint8_t *>(&be), sizeof(T)); return; }
    if (MemoryInline::IsMmioAddress(a)) {
        if (a == 0xCC00300Cu) { fifo_awal = uint32_t(v) & 0x3FFFFFE0u; return; }
        if (a == 0xCC003010u) { fifo_akhir = uint32_t(v) & 0x3FFFFFE0u; return; }
        if (a == 0xCC003014u) { fifo_titik = uint32_t(v) & 0x3FFFFFE0u; fifo_sejak = gx_byte_tulis(); return; }
        if (a == 0xCC000002u) {
            if (uint32_t(v) & 2 && !(cp_cr & 2)) henti_byte = gx_byte_tulis();
            cp_cr = uint32_t(v) & 0xFFFF;
            return;
        }
        last_mmio = a;
        if (mmio_writes++ < 200) host_log("[mmio] tulis 0x%08X = 0x%llX", a, (unsigned long long)v);
        return;
    }
    bad_access("tulis", a);
}
float bits_f(uint32_t b) { float f; std::memcpy(&f, &b, 4); return f; }
double bits_d(uint64_t b) { double d; std::memcpy(&d, &b, 8); return d; }
}  // namespace

namespace MemoryInline {
PageEntry g_pageTable[kPageCount];
uintptr_t g_fullPageBias[kPageCount], g_fullReadablePageBias[kPageCount], g_fullWritablePageBias[kPageCount];
const SparseWritablePageTable *g_sparseWritablePageTables[kPageCount];
uint8_t g_deferredReadCoveredPages[kPageCount];

uint8_t Read8Slow(uint32_t a) { return rd<uint8_t>(a); }
uint16_t Read16Slow(uint32_t a) { return rd<uint16_t>(a); }
uint32_t Read32Slow(uint32_t a) { return rd<uint32_t>(a); }
uint64_t Read64Slow(uint32_t a) { return rd<uint64_t>(a); }
float ReadFloat32Slow(uint32_t a) { return bits_f(rd<uint32_t>(a)); }
double ReadFloat64Slow(uint32_t a) { return bits_d(rd<uint64_t>(a)); }
void Write8Slow(uint32_t a, uint8_t v) { wr<uint8_t>(a, v); }
void Write16Slow(uint32_t a, uint16_t v) { wr<uint16_t>(a, v); }
void Write32Slow(uint32_t a, uint32_t v) { wr<uint32_t>(a, v); }
void Write64Slow(uint32_t a, uint64_t v) { wr<uint64_t>(a, v); }
void WriteFloat32Slow(uint32_t a, double v) { wr<uint32_t>(a, ConvertPpcDoubleToSingleBits(v)); }
void WriteFloat64Slow(uint32_t a, double v) { uint64_t b; std::memcpy(&b, &v, 8); wr<uint64_t>(a, b); }
template <typename T> T ReadResolvedFallback(uint32_t a) { return rd<T>(a); }
template uint8_t ReadResolvedFallback<uint8_t>(uint32_t);
template uint16_t ReadResolvedFallback<uint16_t>(uint32_t);
template uint32_t ReadResolvedFallback<uint32_t>(uint32_t);
double ReadResolvedFallbackFloat32(uint32_t a) { return bits_f(rd<uint32_t>(a)); }
double ReadResolvedFallbackFloat64(uint32_t a) { return bits_d(rd<uint64_t>(a)); }
template <typename T> void WriteResolvedFallback(uint32_t a, T v) { wr<T>(a, v); }
template void WriteResolvedFallback<uint8_t>(uint32_t, uint8_t);
template void WriteResolvedFallback<uint16_t>(uint32_t, uint16_t);
template void WriteResolvedFallback<uint32_t>(uint32_t, uint32_t);
void WriteResolvedFallbackFloat32(uint32_t a, double v) { WriteFloat32Slow(a, v); }
void WriteResolvedFallbackFloat64(uint32_t a, double v) { WriteFloat64Slow(a, v); }
bool ResolveDeferredReads(uint32_t, size_t) { return true; }
}  // namespace MemoryInline

#ifndef __SWITCH__   // dipakai objek penjadwal hasil tools/terjemah_sim.py
extern "C" uintptr_t mw3_sched_bias[MemoryInline::kPageCount];
uintptr_t mw3_sched_bias[MemoryInline::kPageCount];
#endif

// DMA locked cache (register 922/923), dipakai NW4R menyusun matriks. Dipanggil PPC_WriteSpr (tools/patch_wc.py):
// kode game menulis register ini langsung di banyak tempat, jadi tidak bisa lewat hook fungsi.
extern "C" void mw3_lc_dma(uint32_t atas, uint32_t bawah) {
    if (!(bawah & 2)) return;
    uint32_t n = (atas & 31) << 2 | (bawah >> 2 & 3);
    n = (n ? n : 128) * 32;
    uint8_t *ram = ptr(0x80000000u | (atas & 0x1FFFFFE0u), n), *lc = ptr(bawah & ~31u, n);
    if (!ram || !lc) { bad_access("DMA", ram ? bawah : atas); return; }
    if (bawah & 16) std::memcpy(lc, ram, n);
    else std::memcpy(ram, lc, n);
}

// dipakai ppc_helpers.cpp (dcbz)
#include "memory.h"
uint8_t *Memory::GetPointer(uint32_t a, size_t len) {
    uint8_t *p = ptr(a, static_cast<uint32_t>(len));
    if (!p) throw 1;
    return p;
}

extern "C" const uint8_t *guest_ptr(uint32_t a, uint32_t len) { return ptr(a, len); }
extern "C" void guest_mmio_status(void) {
    host_log("[status] mmio baca=%llu tulis=%llu terakhir=0x%08X akses_salah=%llu",
             (unsigned long long)mmio_reads, (unsigned long long)mmio_writes, last_mmio, (unsigned long long)bad);
}

static bool siapkan_blok() {
#ifdef __SWITCH__
    // rata 2 MB: kernel bisa memetakannya dengan halaman besar, jadi lebih jarang mencari tabel halaman
    uint8_t *blok = static_cast<uint8_t *>(memalign(2u << 20, BLOK_N));
#else
    void *m = mmap(nullptr, BLOK_N, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    uint8_t *blok = m == MAP_FAILED ? nullptr : static_cast<uint8_t *>(m);
#endif
    if (!blok) { host_log("memori kurang: perlu %u MB. Buka lewat game (tahan R), bukan lewat album", BLOK_N >> 20); return false; }
    mem1 = blok; mem2 = blok + 0x10000000;
    lcache = blok + (LC_ALAMAT - 0x80000000u);
    std::memset(mem1, 0, MEM1_N); std::memset(mem2, 0, MEM2_N); std::memset(lcache, 0, LC_N);
    g_mw3BlokDasar = reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(blok) - 0x80000000u);
#ifndef __SWITCH__
    g_mw3Dasar = g_mw3BlokDasar;
#endif
    return true;
}
extern "C" int guest_load_dol(const char *path) {
    if (!siapkan_blok()) return 4;
    for (uint32_t base : {0x00000000u, 0x80000000u, 0xC0000000u}) map_fast(base, mem1, MEM1_N);
    for (uint32_t base : {0x10000000u, 0x90000000u, 0xD0000000u}) map_fast(base, mem2, MEM2_N);
    map_fast(LC_ALAMAT, lcache, MemoryInline::kPageSize + 1);
    FILE *f = std::fopen(path, "rb");
    if (!f) { host_log("tidak bisa membuka %s", path); return 1; }
    uint8_t h[0x100];
    if (std::fread(h, 1, sizeof h, f) != sizeof h) { std::fclose(f); return 2; }
    auto be = [&](int o) { uint32_t v; std::memcpy(&v, h + o, 4); return __builtin_bswap32(v); };
    // BSS dinolkan dulu: rentangnya bisa menimpa section data kecil
    if (uint8_t *p = ptr(be(0xD8), be(0xDC))) std::memset(p, 0, be(0xDC));
    for (int i = 0; i < 18; i++) {
        uint32_t off = be(i * 4), addr = be(0x48 + i * 4), size = be(0x90 + i * 4);
        if (!size) continue;
        uint8_t *p = ptr(addr, size);
        if (!p || std::fseek(f, off, SEEK_SET) || std::fread(p, 1, size, f) != size) { std::fclose(f); host_log("section %d rusak", i); return 3; }
    }
    std::fclose(f);
    // variabel low-memory yang biasanya diisi apploader/IOS
    struct { uint32_t a, v; } init[] = {
        {0x80000020, 0x0D15EA5E}, {0x80000024, 1}, {0x80000028, 0x01800000}, {0x8000002C, 0x00000023},
        {0x80000034, 0x817FEC60}, {0x800000F0, 0x01800000}, {0x800000F8, 243000000}, {0x800000FC, 729000000},
        {0x80003100, 0x01800000}, {0x80003104, 0x01800000}, {0x80003118, 0x04000000}, {0x8000311C, 0x04000000},
        {0x80003120, 0x93600000}, {0x80003124, 0x90000800}, {0x80003128, 0x935E0000},
        {0x80003130, 0x935E0000}, {0x80003134, 0x93600000}, {0x80003138, 0x00000011}};
    for (auto &e : init) wr<uint32_t>(e.a, e.v);
    static const char id[8] = {'S', 'M', '8', 'E', '5', '2', 0, 0};
    std::memcpy(mem1, id, sizeof id);
    return 0;
}
