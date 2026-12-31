// Pemecah kendala fisika (804F6B78): ragdoll, mobil, dan reruntuhan yang bergerak. Aslinya memanggil sekitar 30 fungsi vektor mungil per
// kendala, ribuan kendala per frame, dan di pertempuran ramai memakan beberapa persen CPU. Di sini rumus yang sama, urutan hitungan
// yang sama, langsung di register vektor; hasilnya identik sampai bit terakhir (diuji berdampingan di simulasi, MW3_UJI_FISIKA).
// Disertakan dari guest.cpp.
#if defined(__aarch64__)
#include <arm_neon.h>
typedef float32x4_t V4;
static inline V4 v_muat(const uint8_t *p) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p))); }
static inline void v_simpan(uint8_t *p, V4 v) { vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(v))); }
static inline V4 v_rata(float x) { return vdupq_n_f32(x); }
static inline V4 v_fma(V4 a, V4 b, V4 c) { return vfmaq_f32(c, a, b); }   // a * b + c
static inline V4 v_pilih(V4 syarat, V4 ya, V4 tidak) { return vbslq_f32(vcgeq_f32(syarat, vdupq_n_f32(0)), ya, tidak); }
#else
typedef float V4 __attribute__((vector_size(16)));
static inline V4 v_muat(const uint8_t *p) { uint32_t w[4]; memcpy(w, p, 16); for (uint32_t &x : w) x = __builtin_bswap32(x); V4 v; memcpy(&v, w, 16); return v; }
static inline void v_simpan(uint8_t *p, V4 v) { uint32_t w[4]; memcpy(w, &v, 16); for (uint32_t &x : w) x = __builtin_bswap32(x); memcpy(p, w, 16); }
static inline V4 v_rata(float x) { return V4{x, x, x, x}; }
static inline V4 v_fma(V4 a, V4 b, V4 c) { V4 r; for (int i = 0; i < 4; i++) r[i] = std::fma(a[i], b[i], c[i]); return r; }
static inline V4 v_pilih(V4 syarat, V4 ya, V4 tidak) { V4 r; for (int i = 0; i < 4; i++) r[i] = syarat[i] >= 0.0f ? ya[i] : tidak[i]; return r; }
#endif
static inline V4 v_dot3(V4 a, V4 b) { return v_rata(std::fma(a[2], b[2], a[0] * b[0]) + a[1] * b[1]); }

static void fisika_pecah(uint8_t *ram, uint32_t n, uint32_t kendala, uint32_t gesek, uint32_t laju, uint32_t putaran, uint32_t urutan, uint32_t alamatTetapan) {
    auto r32 = [ram](uint32_t a) { uint32_t v; memcpy(&v, ram + a, 4); return __builtin_bswap32(v); };
    auto w32 = [ram](uint32_t a, uint32_t v) { v = __builtin_bswap32(v); memcpy(ram + a, &v, 4); };
    const V4 tetapan = v_muat(ram + alamatTetapan);   // dua pasang: batas topeng, lalu nol
    const V4 k = {tetapan[0], tetapan[1], tetapan[0], tetapan[1]}, nol = {tetapan[2], tetapan[3], tetapan[2], tetapan[3]};
    uint32_t acak = 0x89ABCDEFu;
    for (uint32_t it = 0; it < putaran; it++) {
        if ((it & 7) == 7)   // urutan kendala diacak tiap 8 putaran
            for (uint32_t j = 1; j < n; j++) {
                acak = acak * 214013u + 2531011u;
                const uint32_t p = urutan + 4 * uint32_t((uint64_t(acak >> 17) * (j + 1)) >> 15), q = urutan + 4 * j;
                const uint32_t a = r32(p), b = r32(q);
                w32(p, b);
                w32(q, a);
            }
        for (uint32_t j = 0; j < n; j++) {
            const uint32_t i = r32(urutan + 4 * j), induk = r32(gesek + 4 * i);
            uint8_t *const c = ram + (kendala + i * 144);
            const uint32_t bB = r32(kendala + i * 144 + 44);
            uint8_t *const vA = ram + (laju + r32(kendala + i * 144 + 28) * 32), *const vB = int32_t(bB) >= 0 ? ram + (laju + bB * 32) : vA;   // negatif = benda diam
            const V4 p = v_muat(c + 128);
            V4 a0 = v_muat(vA), a1 = v_muat(vA + 16), c0 = v_muat(c);
            const V4 c1 = v_muat(c + 16), e0 = v_muat(c + 64), e1 = v_muat(c + 80);
            V4 b0 = nol, b1 = nol, d0 = nol, d1 = nol;
            if (int32_t(bB) >= 0) { b0 = v_muat(vB); b1 = v_muat(vB + 16); d0 = v_muat(c + 32); d1 = v_muat(c + 48); }
            V4 bawah = v_rata(p[0]), atas = v_rata(p[1]);
            const V4 lama = v_rata(c0[3]);
            if (int32_t(induk) >= 0) {   // gesekan: batasnya mengikuti dorongan kendala induknya
                atas = atas * v_rata(v_muat(ram + (kendala + induk * 144))[3]);
                bawah = -atas;
            }
            V4 d = v_fma(lama, -v_rata(p[3]), v_rata(p[2]));
            d = d - v_dot3(a0, c0);
            d = d - v_dot3(a1, c1);
            if (int32_t(bB) >= 0) {
                d = d - v_dot3(b0, d0);
                d = d - v_dot3(b1, d1);
            }
            V4 baru = lama + d;
            const V4 ta = v_pilih(atas - baru, k - k, k), tb = v_pilih(baru - bawah, k - k, k);
            baru = v_pilih(-ta, baru, atas);
            baru = v_pilih(-tb, baru, bawah);
            c0[3] = baru[3];
            d = baru - lama;
            v_simpan(c, c0);
            a0 = v_fma(d, e0, a0);
            a1 = v_fma(d, e1, a1);
            if (int32_t(bB) >= 0) {
                v_simpan(vB, v_fma(d, v_muat(c + 96), b0));
                v_simpan(vB + 16, v_fma(d, v_muat(c + 112), b1));
            }
            v_simpan(vA, a0);
            v_simpan(vA + 16, a1);
        }
    }
}
static void fisika(CpuContext *c, void (*asli)(CpuContext *), uint32_t tetapan) {
    const uint32_t n = c->gpr[3], kendala = c->gpr[4], gesek = c->gpr[5], laju = c->gpr[6], urutan = c->gpr[8];
    uint8_t *const ram = const_cast<uint8_t *>(guest_ptr(0x80000000u, 4)) - 0x80000000u;
    // semua larik harus di RAM utuh; kalau tidak, kode aslinya yang jalan
    if (!guest_ptr(c->gpr[7], 4) || !n || n > 100000 || !guest_ptr(kendala, 144) || !guest_ptr(gesek, n * 4) || !guest_ptr(laju, 32) || !guest_ptr(urutan, n * 4)) {
        asli(c);
        return;
    }
#ifdef MW3_UJI_FISIKA
    static uint64_t uji, beda;
    uint32_t batas = 0;
    for (uint32_t i = 0; i < n; i++) { uint32_t a, b; memcpy(&a, ram + kendala + i * 144 + 28, 4); memcpy(&b, ram + kendala + i * 144 + 44, 4); for (uint32_t v : {__builtin_bswap32(a), __builtin_bswap32(b)}) if (int32_t(v) >= 0) batas = std::max(batas, v); }
    const struct { uint32_t a, n; } blok[3] = {{kendala, (n + 1) * 144}, {laju, (batas + 1) * 32}, {urutan, n * 4}};
    std::vector<uint8_t> awal[3], hasil[3];
    for (int i = 0; i < 3; i++) awal[i].assign(ram + blok[i].a, ram + blok[i].a + blok[i].n);
    fisika_pecah(ram, n, kendala, gesek, laju, MemoryInline::Read32Slow(c->gpr[7]), urutan, tetapan);
    for (int i = 0; i < 3; i++) { hasil[i].assign(ram + blok[i].a, ram + blok[i].a + blok[i].n); memcpy(ram + blok[i].a, awal[i].data(), blok[i].n); }
    const uint32_t putaran = MemoryInline::Read32Slow(c->gpr[7]);
    asli(c);
    bool sama = true;
    for (int i = 0; i < 3; i++) sama = sama && !memcmp(hasil[i].data(), ram + blok[i].a, blok[i].n);
    uji++; beda += !sama;
    if (uji <= 5 || uji % 500 == 0 || (!sama && beda < 10)) host_log("[uji] fisika n=%u benda=%u putaran=%u uji=%llu beda=%llu", n, batas, putaran, (unsigned long long)uji, (unsigned long long)beda);
#else
    fisika_pecah(ram, n, kendala, gesek, laju, MemoryInline::Read32Slow(c->gpr[7]), urutan, tetapan);
#endif
}
