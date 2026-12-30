// Bahasa kecil untuk kode hasil tools/terjemah_sim.py (hanya simulasi di PC; NRO memakai WiiCompiled).
// Register FPU disimpan sebagai dua double (ps0, ps1): butuh PPC_FPR yang sudah diganti tools/sim_lokal.sh.
#pragma once
#include "guest_abi/cpu_context.h"
#include "guest_abi/memory_access.h"
#include <cmath>
#include <cstdint>
#include <cstring>
typedef uint32_t u32; typedef int32_t s32; typedef uint64_t u64; typedef int64_t s64; typedef uint8_t u8; typedef uint16_t u16;
typedef CpuContext C;
#define G(n) c->gpr[n]
#define F0(n) c->fpr[n].d
#define F1(n) c->fpr[n].p1
#define FR(n) c->fpr[n].raw
#define AL static inline __attribute__((always_inline))
extern "C" [[noreturn]] void sim_henti(C *c, u32 pc, const char *sebab);
void sim_lompat(C *c, u32 ke);                 // panggilan tidak langsung
u32 sim_spr(C *c, u32 n); void sim_mtspr(C *c, u32 n, u32 v); u64 sim_tb();

#define BIAS(a) MemoryInline::g_fullReadablePageBias[(a) >> MemoryInline::kPageShift]
#define MUAT(nama, T, swap, lambat) AL T nama(u32 a) { const uintptr_t b = BIAS(a); \
    if (__builtin_expect(b != 0, 1)) { T v; memcpy(&v, (void *)(b - 1 + a), sizeof v); return swap(v); } return MemoryInline::lambat(a); }
#define SIMPAN(nama, T, swap, lambat) AL void nama(u32 a, T v) { const uintptr_t b = BIAS(a); \
    if (__builtin_expect(b != 0, 1)) { v = swap(v); memcpy((void *)(b - 1 + a), &v, sizeof v); return; } \
    if (a == MW3_FIFO) { v = swap(v); mw3_fifo(&v, sizeof v); return; } MemoryInline::lambat(a, v); }
MUAT(L8, u8, , Read8Slow) MUAT(L16, u16, __builtin_bswap16, Read16Slow) MUAT(L32, u32, __builtin_bswap32, Read32Slow) MUAT(L64, u64, __builtin_bswap64, Read64Slow)
SIMPAN(S8, u8, , Write8Slow) SIMPAN(S16, u16, __builtin_bswap16, Write16Slow) SIMPAN(S32, u32, __builtin_bswap32, Write32Slow) SIMPAN(S64, u64, __builtin_bswap64, Write64Slow)

AL double bd(u64 x) { double d; memcpy(&d, &x, 8); return d; }
AL u64 db(double d) { u64 x; memcpy(&x, &d, 8); return x; }
AL double sf(u32 x) { float f; memcpy(&f, &x, 4); return f; }
AL u32 fs(double d) { float f = (float)d; u32 x; memcpy(&x, &f, 4); return x; }
AL double R(double d) { return (double)(float)d; }
AL void isi(C *c, int n, double v) { v = R(v); F0(n) = v; F1(n) = v; }
AL void pas(C *c, int n, double a, double b) { F0(n) = R(a); F1(n) = R(b); }

AL void crs(C *c, int f, u32 v) { const int s = 28 - 4 * f; c->cr = (c->cr & ~(15u << s)) | v << s; }
AL void cmpS(C *c, int f, s32 a, s32 b) { crs(c, f, a < b ? 8 : a > b ? 4 : 2); }
AL void cmpU(C *c, int f, u32 a, u32 b) { crs(c, f, a < b ? 8 : a > b ? 4 : 2); }
AL void cmpF(C *c, int f, double a, double b) { crs(c, f, a < b ? 8 : a > b ? 4 : a == b ? 2 : 1); }
AL void rc(C *c, u32 v) { cmpS(c, 0, (s32)v, 0); }
AL u32 crb(C *c, int b) { return c->cr >> (31 - b) & 1; }
AL void crw(C *c, int b, u32 v) { c->cr = (c->cr & ~(1u << (31 - b))) | (v & 1) << (31 - b); }
AL u32 ca(C *c) { return c->xer >> 29 & 1; }
AL void sca(C *c, u32 v) { c->xer = (c->xer & ~(1u << 29)) | v << 29; }
AL u32 add3(C *c, u32 a, u32 b, u32 k) { const u64 r = (u64)a + b + k; sca(c, r >> 32); return (u32)r; }
AL u32 sraw(C *c, u32 v, u32 n) { n &= 63; const s32 x = (s32)v;
    if (n > 31) { sca(c, x < 0); return x < 0 ? ~0u : 0; } sca(c, x < 0 && n && (v << (32 - n))); return (u32)(x >> n); }
AL u32 rol(u32 v, u32 n) { n &= 31; return n ? v << n | v >> (32 - n) : v; }
AL u32 clz(u32 v) { return v ? __builtin_clz(v) : 32; }
AL u32 divw(u32 a, u32 b) { return !b || (a == 0x80000000u && b == ~0u) ? ((s32)a < 0 ? ~0u : 0) : (u32)((s32)a / (s32)b); }
AL u64 fctiw(double v, bool nol) { s32 r;
    if (v != v) r = INT32_MIN; else if (v >= 2147483647.0) r = INT32_MAX; else if (v <= -2147483648.0) r = INT32_MIN;
    else r = nol ? (s32)v : (s32)std::nearbyint(v);
    return 0xFFF8000000000000ull | (u32)r; }

// paired single terkuantisasi: GQR menentukan jenis (0 float, 4 u8, 5 u16, 6 s8, 7 s16) dan skala
AL double skala(int s) { return std::ldexp(1.0, s); }
AL double q1(u32 &a, u32 t) { double v;
    switch (t) { case 4: v = L8(a); a += 1; break; case 5: v = L16(a); a += 2; break;
        case 6: v = (int8_t)L8(a); a += 1; break; case 7: v = (int16_t)L16(a); a += 2; break; default: v = sf(L32(a)); a += 4; return v; }
    return v; }
AL void psql(C *c, int d, u32 a, int w, int i) { const u32 q = c->gqr[i] >> 16; const u32 t = q & 7;
    if (__builtin_expect(t < 4, 1)) { F0(d) = sf(L32(a)); F1(d) = w ? 1.0 : sf(L32(a + 4)); return; }
    int s = q >> 8 & 63; if (s > 31) s -= 64; const double k = skala(-s);
    F0(d) = R(q1(a, t) * k); F1(d) = w ? 1.0 : R(q1(a, t) * k); }
AL double jepit(double v, double lo, double hi) { return v != v ? 0 : v < lo ? lo : v > hi ? hi : v; }
AL void s1(u32 &a, u32 t, double v) {
    switch (t) { case 4: S8(a, (u8)jepit(v, 0, 255)); a += 1; break; case 5: S16(a, (u16)jepit(v, 0, 65535)); a += 2; break;
        case 6: S8(a, (u8)(int8_t)jepit(v, -128, 127)); a += 1; break; case 7: S16(a, (u16)(int16_t)jepit(v, -32768, 32767)); a += 2; break;
        default: S32(a, fs(v)); a += 4; } }
AL void psqst(C *c, int d, u32 a, int w, int i) { const u32 q = c->gqr[i], t = q & 7;
    if (__builtin_expect(t < 4, 1)) { S32(a, fs(F0(d))); if (!w) S32(a + 4, fs(F1(d))); return; }
    int s = q >> 8 & 63; if (s > 31) s -= 64; const double k = skala(s);
    s1(a, t, R(F0(d) * k)); if (!w) s1(a, t, R(F1(d) * k)); }
AL void dcbz(u32 a) { a &= ~31u; for (int i = 0; i < 32; i += 4) S32(a + i, 0); }
