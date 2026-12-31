// Perintah gambar GX -> daftar perintah GPU: vertex dibaca ke bentuk tetap, register XF/TEV dirangkum jadi blok
// UBO dan kunci pipeline. Transformasi, cahaya, dan TEV dikerjakan shader. Disertakan dari gx.cpp.
uint32_t xf[0x1060], arr_base[16], arr_stride[16];
int32_t tevraw[8][4];              // [0-3] register PREV..C2, [4-7] konstanta K0-K3 (r, g, b, a)
// ada register yang nilainya berubah sejak perintah gambar terakhir; ubah_xfreg = XF selain matriks dan lampu
bool ubah_xf = true, ubah_xfreg = true, ubah_bp = true;
uint32_t kotor_xf = ~0u;           // bagian BlokXf yang harus diisi ulang: bit alamat / 256, bit 31 = register
GxFrame g_build, g_ready;          // sedang disusun / siap diambil thread tampilan
void tahan_tekstur(std::shared_ptr<const GxTexture> t) { g_build.tekstur.push_back(std::move(t)); }
bool g_has_ready;
pthread_mutex_t front_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t front_cond = PTHREAD_COND_INITIALIZER;
uint64_t g_tunggu_layar;           // lama pengurai menunggu frame sebelumnya diambil GPU

bool cek_garis = true, pakai_garis;   // ada koordinat tekstur yang dihitung dari garis singgung (normal ke-2 dan ke-3 di vertex)?

float xff(uint32_t a) { float f; memcpy(&f, &xf[a], 4); return f; }

void xf_write(uint32_t a, uint32_t v) {
    if (a >= 0x1060 || xf[a] == v) return;
    xf[a] = v;
    ubah_xf = true;
    if (a >= 0x103F && a <= 0x1047) cek_garis = true;
    if (a < 0x1000) {
        kotor_xf |= 1u << (a >> 8);
        if (a >> 8 == 5) ubah_xfreg = true;         // matriks kedua koordinat tekstur ikut menentukan shader (post_identitas)
    }
    else { kotor_xf |= 1u << 31; ubah_xfreg = true; }
}
void xf_indexed(int array, uint32_t cmd) {
    const uint32_t index = cmd >> 16, len = ((cmd >> 12) & 0xF) + 1, at = cmd & 0xFFF;
    const uint8_t *p = phys(arr_base[array] + index * arr_stride[array], len * 4);
    for (uint32_t i = 0; p && i < len; i++) xf_write(at + i, be32(p + 4 * i));
}
void tev_register(uint32_t reg, uint32_t data) {
    int32_t *r = tevraw[((data >> 23) & 1) * 4 + ((reg >> 1) & 3)];
    auto s11 = [](uint32_t v) { return int32_t(v << 21) >> 21; };
    const int i = reg & 1 ? 2 : 0, j = reg & 1 ? 1 : 3;
    const int32_t a = s11(data), b = s11(data >> 12);
    if (r[i] == a && r[j] == b) return;
    r[i] = a; r[j] = b;
    ubah_bp = true;
}

// ---------------- blok register untuk shader ----------------
// blok yang isinya sama dengan blok sejenis sebelumnya di frame ini dipakai ulang
struct Lalu { bool ada; uint32_t at; } g_xf_lalu, g_tev_lalu;
uint32_t taruh(const void *p, size_t n, Lalu &l) {
    if (l.ada && !memcmp(g_build.reg.data() + l.at, p, n)) return l.at;
    const size_t at = g_build.reg.size();
    g_build.reg.resize(at + ((n + 255) & ~size_t(255)));
    memcpy(g_build.reg.data() + at, p, n);
    l = {true, uint32_t(at)};
    return uint32_t(at);
}
void warna4(float *o, uint32_t v) { for (int i = 0; i < 4; i++) o[i] = float(v >> (24 - 8 * i) & 255) / 255.0f; }

// Kilau senjata di tempat teduh (config: kilau_senjata). Game hanya memberi senjata cahaya kilau (kanal 1, lampu 3) saat kena matahari;
// di tempat teduh bahannya digambar tekstur x cahaya sekitar saja. Bila setelan menyala, cahaya kilau yang sama bentuknya ditambahkan dengan
// warna cahaya sekitar dan arah matahari terakhir.
bool g_kilau;
float g_surya[3] = {-0.27f, 0.80f, 0.53f};          // arah matahari di ruang kamera, dari lampu 0 yang terakhir dikirim game (jaraknya 10000)
void pasang_kilau(BlokXf &x) {
    auto &l = x.lampu[3];
    float h[3] = {g_surya[0], g_surya[1], g_surya[2] + 1}, n = 1e-6f;
    for (float v : h) n += v * v;
    n = 1 / sqrtf(n);
    for (int i = 0; i < 3; i++) { l.pos[i] = g_surya[i] * 1e6f; l.dir[i] = h[i] * n; l.warna[i] = std::min(1.0f, x.amb[0][i] * 1.2f); }
    l.warna[3] = 1;
    l.cosatt[0] = l.cosatt[1] = 0; l.cosatt[2] = 1;
    l.distatt[0] = 4; l.distatt[1] = 0; l.distatt[2] = -3;
    for (int i = 0; i < 4; i++) { x.mat[1][i] = 1; x.amb[1][i] = 0; }
}
uint32_t taruh_xf(const BlokXf &b) {
    if (!g_kilau) return taruh(&b, sizeof b, g_xf_lalu);
    static BlokXf x;
    x = b;
    pasang_kilau(x);
    return taruh(&x, sizeof x, g_xf_lalu);
}
uint32_t blok_xf() {
    static BlokXf b;
    const uint32_t k = kotor_xf;
    kotor_xf = 0;
    if (k & 0xF) memcpy(b.pos, xf, sizeof b.pos);
    if (k & 0x10) for (int i = 0; i < 32; i++) memcpy(b.nrm[i], &xf[0x400 + i * 3], 12);
    if (k & 0x20) memcpy(b.post, &xf[0x500], sizeof b.post);
    if (k & 0x40) for (int i = 0; i < 8; i++) {
        const uint32_t at = 0x600 + i * 16;
        warna4(b.lampu[i].warna, xf[at + 3]);
        memcpy(b.lampu[i].cosatt, &xf[at + 4], 12);
        memcpy(b.lampu[i].distatt, &xf[at + 7], 12);
        memcpy(b.lampu[i].pos, &xf[at + 10], 12);
        memcpy(b.lampu[i].dir, &xf[at + 13], 12);
    }
    if (k & 0x40) {
        const float *q = b.lampu[0].pos, j = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
        if (j > 9000 && j < 11000) for (int i = 0; i < 3; i++) g_surya[i] = q[i] / j;
    }
    if (!(k >> 31)) return taruh_xf(b);
    for (int i = 0; i < 2; i++) { warna4(b.amb[i], xf[0x100A + i]); warna4(b.mat[i], xf[0x100C + i]); }
    for (int i = 0; i < 4; i++) b.proj[i] = xff(0x1020 + i);
    b.projz[0] = xff(0x1024); b.projz[1] = xff(0x1025); b.projz[2] = float(xf[0x1026] & 1);
    const float ox = float((bpreg[0x59] & 0x3FF) * 2), oy = float(((bpreg[0x59] >> 10) & 0x3FF) * 2);
    b.vp[0] = xff(0x101A); b.vp[1] = xff(0x101B); b.vp[2] = xff(0x101D) - ox; b.vp[3] = xff(0x101E) - oy;
    b.vpz[0] = xff(0x101C) / 16777216.0f; b.vpz[1] = xff(0x101F) / 16777216.0f; b.vpz[2] = GX_WIDTH; b.vpz[3] = GX_HEIGHT;
    b.mtx[0] = xf[0x1018]; b.mtx[1] = xf[0x1019];
    return taruh_xf(b);
}
float float20(uint32_t v) {        // bilangan 20 bit register kabut
    const uint32_t bits = ((v >> 19) & 1) << 31 | ((v >> 11) & 255) << 23 | (v & 0x7FF) << 12;
    float f; memcpy(&f, &bits, 4); return f;
}
uint32_t blok_tev() {
    static BlokTev b;
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 4; k++) {
            b.reg0[i][k] = float(tevraw[i][k]) / 255.0f;
            b.reg8[i][k] = float(tevraw[i][k] & 255) / 255.0f;
            b.konst[i][k] = float(tevraw[4 + i][k] & 255) / 255.0f;
        }
    float koord[8][2], ukur[8][2];
    for (int i = 0; i < 8; i++) {
        int w, h; tex_size(i, w, h);
        ukur[i][0] = float(w); ukur[i][1] = float(h);
        koord[i][0] = float((bpreg[0x30 + 2 * i] & 0xFFFF) + 1);
        koord[i][1] = float((bpreg[0x31 + 2 * i] & 0xFFFF) + 1);
    }
    const uint32_t ntahap = ((bpreg[0] >> 10) & 15) + 1;
    static uint32_t isi_tahap = 16;
    if (isi_tahap > ntahap) memset(b.skala[ntahap], 0, (isi_tahap - ntahap) * sizeof b.skala[0]);
    isi_tahap = ntahap;
    for (uint32_t s = 0; s < ntahap; s++)
        for (int k = 0; k < 2; k++) {
            const uint32_t o = bpreg[0x28 + s / 2] >> (s & 1 ? 12 : 0);
            b.skala[s][k] = koord[o >> 3 & 7][k] / ukur[o & 7][k];
            b.skala[s][2 + k] = koord[o >> 3 & 7][k];
        }
    static bool isi_ind = true;
    const bool ind = bpreg[0] >> 16 & 7;       // bagian tekstur tak langsung hanya dibaca bila dipakai
    if (!ind && isi_ind) { memset(b.skalat, 0, sizeof b.skalat); memset(b.indm, 0, sizeof b.indm); }
    isi_ind = ind;
    if (ind) for (int i = 0; i < 4; i++) {
        const uint32_t rf = bpreg[0x27] >> (6 * i), sk = bpreg[0x25 + i / 2] >> (i & 1 ? 8 : 0);
        for (int k = 0; k < 2; k++) b.skalat[i][k] = koord[rf >> 3 & 7][k] / float(1u << (sk >> (4 * k) & 15)) / ukur[rf & 7][k];
    }
    auto s11 = [](uint32_t v) { return int32_t(v << 21) >> 21; };
    if (ind) for (int i = 0; i < 3; i++) {
        const uint32_t p = bpreg[6 + 3 * i], q = bpreg[7 + 3 * i], r = bpreg[8 + 3 * i];
        const float s = ldexpf(1.0f, int((p >> 22 & 3) | (q >> 22 & 3) << 2 | (r >> 22 & 3) << 4) - 17);
        const float m[8] = {s11(p) * s / 1024, s11(q) * s / 1024, s11(r) * s / 1024, s / 256, s11(p >> 11) * s / 1024, s11(q >> 11) * s / 1024, s11(r >> 11) * s / 1024, 0};
        memcpy(b.indm[2 * i], m, sizeof m);
    }
    b.lain[0] = float(bpreg[0xF3] & 255); b.lain[1] = float((bpreg[0xF3] >> 8) & 255); b.lain[2] = float(bpreg[0x42] & 255) / 255.0f;
    const uint32_t kw = bpreg[0xF2];
    for (int k = 0; k < 3; k++) b.kabutw[k] = float(kw >> (16 - 8 * k) & 255) / 255.0f;
    b.kabutp[0] = float20(bpreg[0xEE]); b.kabutp[1] = float(bpreg[0xEF] & 0xFFFFFF); b.kabutp[2] = float20(bpreg[0xF1]);
    b.kabutp[3] = float(1u << (bpreg[0xF0] & 31));
    return taruh(&b, sizeof b, g_tev_lalu);
}

// ---------------- vertex ----------------
struct Attr { uint32_t mode, at, fmt, n; float scale; const uint8_t *base; uint32_t limit, stride, size; };
struct Plan { uint64_t sidik; uint32_t versi, vfmt, stride, nmtx; uint8_t mtx_ke[9]; Attr pos, nrm, col[2], uv[8], garis[2]; };
Plan g_plan[8];
uint32_t bagian_byte(uint32_t fmt) { return comp_bytes(fmt); }

void attr_dasar(Attr &x, int array) {
    if (x.mode < 2) return;
    const uint32_t ram = arr_base[array] & 0x1FFFFFFF;
    x.limit = ram < 0x01800000u ? 0x01800000u - ram : ram >= 0x10000000u && ram < 0x14000000u ? 0x14000000u - ram : 0;
    x.base = x.limit ? phys(ram, 1) : nullptr;
    if (!x.base) x.limit = 0;
    x.stride = arr_stride[array];
}
const Plan &plan_vertex(uint32_t f) {
    Plan &pl = g_plan[f];
    if (cek_garis) {
        cek_garis = false;
        bool ada = false;
        for (uint32_t i = 0; i < std::min(xf[0x103F] & 15, 8u); i++) {
            const uint32_t r = xf[0x1040 + i];
            ada |= !(r >> 4 & 7) && ((r >> 7 & 31) == 3 || (r >> 7 & 31) == 4);
        }
        if (ada != pakai_garis) { pakai_garis = ada; g_susunan++; }
    }
    if (pl.versi == g_susunan) return pl;
    const uint32_t a = vat_a[f], b = vat_b[f], cg = vat_c[f];
    pl = Plan{};
    pl.versi = g_susunan;
    uint32_t at = 0;
    for (int i = 0; i < 9; i++)
        if ((vcd_lo >> i) & 1) { pl.mtx_ke[pl.nmtx++] = uint8_t(i); at++; }
    const uint32_t pm = (vcd_lo >> 9) & 3, pf = (a >> 1) & 7, pn = (a & 1) ? 3 : 2;
    pl.pos = {pm, at, pf, pn, pf < 4 ? 1.0f / float(1u << ((a >> 4) & 31)) : 1.0f};
    pl.pos.size = comp_bytes(pf) * pn;
    at += attr(pm, pl.pos.size);
    const uint32_t nm = (vcd_lo >> 11) & 3, nbt = (a >> 9) & 1, nf = (a >> 10) & 7;
    pl.nrm = {nm, at, nf, 3, nf == 1 ? 1 / 64.0f : nf == 3 ? 1 / 16384.0f : 1.0f};
    pl.nrm.size = comp_bytes(nf) * 3;
    if (nm == 1) at += comp_bytes(nf) * (nbt ? 9 : 3);
    else if (nm) at += (nm == 2 ? 1 : 2) * ((nbt && (a >> 31)) ? 3 : 1);
    for (int i = 0; i < 2; i++) {
        const uint32_t m = (vcd_lo >> (13 + 2 * i)) & 3, cf = (a >> (14 + 4 * i)) & 7;
        pl.col[i] = {m, at, cf, 1, 0};
        pl.col[i].size = color_bytes(cf);
        at += attr(m, color_bytes(cf));
    }
    const uint32_t cnt[8] = {(a >> 21) & 1, b & 1, (b >> 9) & 1, (b >> 18) & 1, (b >> 27) & 1, (cg >> 5) & 1, (cg >> 14) & 1, (cg >> 23) & 1};
    const uint32_t fmt[8] = {(a >> 22) & 7, (b >> 1) & 7, (b >> 10) & 7, (b >> 19) & 7, (b >> 28) & 7, (cg >> 6) & 7, (cg >> 15) & 7, (cg >> 24) & 7};
    const uint32_t frac[8] = {(a >> 25) & 31, (b >> 4) & 31, (b >> 13) & 31, (b >> 22) & 31, cg & 31, (cg >> 9) & 31, (cg >> 18) & 31, (cg >> 27) & 31};
    uint32_t nuv = 0;
    for (uint32_t i = 0; i < 8; i++) {
        const uint32_t m = (vcd_hi >> (2 * i)) & 3, n = cnt[i] ? 2 : 1, size = comp_bytes(fmt[i]) * n;
        pl.uv[i] = {m, at, fmt[i], n, fmt[i] < 4 ? 1.0f / float(1u << frac[i]) : 1.0f};
        pl.uv[i].size = size;
        at += attr(m, size);
        if (m) nuv = i + 1;
        attr_dasar(pl.uv[i], 4 + int(i));
    }
    attr_dasar(pl.pos, 0);
    attr_dasar(pl.nrm, 1);
    const bool garis = pakai_garis && nm && nbt && nuv <= 6;
    if (garis) for (uint32_t i = 0; i < 2; i++) {
        Attr &g = pl.garis[i];
        const uint32_t geser = (i + 1) * pl.nrm.size;
        g = pl.nrm;
        if (nm == 1) g.at += geser;
        else {
            if (a >> 31) g.at += (i + 1) * (nm == 2 ? 1 : 2);     // tiga indeks terpisah
            g.base = g.limit > geser ? g.base + geser : nullptr;
            g.limit = g.base ? g.limit - geser : 0;
        }
    }
    attr_dasar(pl.col[0], 2);
    attr_dasar(pl.col[1], 3);
    // sidik susunan: format, larik sumber, dan langkahnya
    uint64_t s = 0xCBF29CE484222325ull;
    auto campur = [&](uint64_t v) { s = (s ^ v) * 0x9E3779B97F4A7C15ull; s ^= s >> 32; };
    campur(uint64_t(a) << 32 | b); campur(uint64_t(cg) << 32 | vcd_lo); campur(vcd_hi | uint64_t(garis) << 32);
    auto larik = [&](const Attr &x) { if (x.mode > 1) { campur(uint64_t(uintptr_t(x.base))); campur(uint64_t(x.stride) << 32 | x.limit); } };
    larik(pl.pos); larik(pl.nrm); larik(pl.col[0]); larik(pl.col[1]);
    for (const Attr &x : pl.uv) larik(x);
    pl.sidik = s;
    pl.vfmt = (nm ? 1 : 0) | (pl.col[0].mode ? 2 : 0) | (pl.col[1].mode ? 4 : 0) | (pl.nmtx ? 8 : 0) | nuv << 4 | (garis ? 256 : 0);
    pl.stride = 12 + (nm ? 12 : 0) + (pl.col[0].mode ? 4 : 0) + (pl.col[1].mode ? 4 : 0) + (pl.nmtx ? 12 : 0) + nuv * 8 + (garis ? 24 : 0);
    return pl;
}
uint32_t color_value(const uint8_t *p, uint32_t fmt) {
    switch (fmt) {
    case 0: return c565(be16(p));
    case 1: case 2: return rgba(p[0], p[1], p[2], 255);
    case 3: { const uint32_t v = be16(p); return rgba((v >> 12) * 17, ((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17); }
    case 4: { const uint32_t v = (p[0] << 16) | (p[1] << 8) | p[2];
              auto c6 = [](uint32_t x) { return (x << 2) | (x >> 4); };
              return rgba(c6(v >> 18), c6((v >> 12) & 63), c6((v >> 6) & 63), c6(v & 63)); }
    default: return rgba(p[0], p[1], p[2], p[3]);
    }
}
// satu atribut untuk semua vertex: pilihan mode dan format di luar putaran
template <class F> void tiap(const uint8_t *src, uint32_t count, uint32_t vsize, const Attr &a, uint8_t *out, uint32_t stride, F f) {
    static const uint8_t nol[36] = {};
    src += a.at;
    if (a.mode == 1) { for (uint32_t i = 0; i < count; i++, src += vsize, out += stride) f(src, out); return; }
    for (uint32_t i = 0; i < count; i++, src += vsize, out += stride) {
        const uint32_t off = (a.mode == 3 ? be16(src) : *src) * a.stride;
        f(off + a.size <= a.limit ? a.base + off : nol, out);
    }
}
template <int N> void angka(const uint8_t *src, uint32_t count, uint32_t vsize, const Attr &a, uint8_t *out, uint32_t stride) {
    const float s = a.scale;
    const uint32_t n = std::min<uint32_t>(a.n, N);
    auto isi = [&](auto baca) {
        tiap(src, count, vsize, a, out, stride, [&](const uint8_t *p, uint8_t *o) {
            float v[N] = {};
            for (uint32_t k = 0; k < n; k++) v[k] = baca(p, k);
            memcpy(o, v, sizeof v);
        });
    };
    if (n == uint32_t(N) && (a.fmt == 3 || a.fmt >= 4)) {      // dua bentuk terbanyak: float dan s16 lengkap
        if (a.fmt >= 4) tiap(src, count, vsize, a, out, stride, [](const uint8_t *p, uint8_t *o) {
            uint64_t v; memcpy(&v, p, 8);
            v = __builtin_bswap64(v); v = v << 32 | v >> 32;
            memcpy(o, &v, 8);
            if (N == 3) { uint32_t w; memcpy(&w, p + 8, 4); w = __builtin_bswap32(w); memcpy(o + 8, &w, 4); }
        });
#ifdef __ARM_NEON
        else if (N == 3) tiap(src, count, vsize, a, out, stride, [s](const uint8_t *p, uint8_t *o) {
            const int16x4_t h = vreinterpret_s16_u8(vrev16_u8(vld1_u8(p)));      // dua byte lebihan masih di RAM game
            const float32x4_t v = vmulq_n_f32(vcvtq_f32_s32(vmovl_s16(h)), s);
            vst1_f32(reinterpret_cast<float *>(o), vget_low_f32(v));
            vst1q_lane_f32(reinterpret_cast<float *>(o) + 2, v, 2);
        });
        else tiap(src, count, vsize, a, out, stride, [s](const uint8_t *p, uint8_t *o) {
            uint32_t w; memcpy(&w, p, 4);
            const int16x4_t h = vreinterpret_s16_u8(vrev16_u8(vreinterpret_u8_u32(vdup_n_u32(w))));
            vst1_f32(reinterpret_cast<float *>(o), vmul_n_f32(vcvt_f32_s32(vget_low_s32(vmovl_s16(h))), s));
        });
#else
        else isi([s](const uint8_t *p, uint32_t k) { return int16_t(be16(p + 2 * k)) * s; });
#endif
        return;
    }
    switch (a.fmt) {
    case 0: isi([s](const uint8_t *p, uint32_t k) { return p[k] * s; }); break;
    case 1: isi([s](const uint8_t *p, uint32_t k) { return int8_t(p[k]) * s; }); break;
    case 2: isi([s](const uint8_t *p, uint32_t k) { return be16(p + 2 * k) * s; }); break;
    case 3: isi([s](const uint8_t *p, uint32_t k) { return int16_t(be16(p + 2 * k)) * s; }); break;
    default: isi([](const uint8_t *p, uint32_t k) { const uint32_t v = be32(p + 4 * k); float f; memcpy(&f, &v, 4); return f; }); break;
    }
}
void tulis_vertex_ke(const Plan &pl, const uint8_t *src, uint32_t count, uint32_t vsize, uint8_t *out) {
    if (pl.pos.mode) angka<3>(src, count, vsize, pl.pos, out, pl.stride);
    else for (uint32_t i = 0; i < count; i++) memset(out + i * pl.stride, 0, 12);
    out += 12;
    if (pl.vfmt & 1) { angka<3>(src, count, vsize, pl.nrm, out, pl.stride); out += 12; }
    for (const Attr &c : pl.col) {
        if (!c.mode) continue;
        tiap(src, count, vsize, c, out, pl.stride, [&](const uint8_t *p, uint8_t *o) { const uint32_t v = color_value(p, c.fmt); memcpy(o, &v, 4); });
        out += 4;
    }
    if (pl.nmtx) {
        uint8_t m[12] = {};
        const uint32_t A = xf[0x1018], B = xf[0x1019];
        for (int i = 0; i < 5; i++) m[i] = (A >> (6 * i)) & 63;
        for (int i = 0; i < 4; i++) m[5 + i] = (B >> (6 * i)) & 63;
        for (uint32_t i = 0; i < count; i++) {
            for (uint32_t k = 0; k < pl.nmtx; k++) m[pl.mtx_ke[k]] = src[i * vsize + k] & 63;
            memcpy(out + i * pl.stride, m, 12);
        }
        out += 12;
    }
    for (uint32_t i = 0; i < (pl.vfmt >> 4 & 15); i++, out += 8) {
        if (pl.uv[i].mode) angka<2>(src, count, vsize, pl.uv[i], out, pl.stride);
        else for (uint32_t k = 0; k < count; k++) memset(out + k * pl.stride, 0, 8);
    }
    if (pl.vfmt & 256) for (const Attr &g : pl.garis) { angka<3>(src, count, vsize, g, out, pl.stride); out += 12; }
}

void tulis_vertex(const Plan &pl, const uint8_t *src, uint32_t count, uint32_t vsize) {
    const size_t awal = g_build.vertex.size();
    g_build.vertex.resize(awal + size_t(count) * pl.stride);
    tulis_vertex_ke(pl, src, count, vsize, g_build.vertex.data() + awal);
}

// ---------------- keadaan gambar ----------------
uint32_t &spek_f(GxPipe &p, int nomor) { return p.spek[GX_SPEK_VERT + nomor - 32]; }

// Matriks kedua koordinat tekstur (0x500) hampir selalu identitas (GX_PTIDENTITY). Shadernya lalu tidak memerlukannya, dan
// tiap piksel tidak perlu membagi koordinat dengan z yang selalu 1.
bool post_identitas(uint32_t ntex) {
    for (uint32_t i = 0; i < ntex; i++) {
        const uint32_t r = xf[0x1050 + i];
        if (r & 256) return false;                  // koordinat dinormalkan dulu
        for (uint32_t b = 0; b < 3; b++)
            for (uint32_t k = 0; k < 4; k++)
                if (xff(0x500 + ((r + b) & 63) * 4 + k) != float(b == k)) return false;
    }
    return true;
}
// Bahan logam senjata tanpa matahari: di rentang kedalaman senjata, satu kanal cahaya tanpa lampu, dua tahap (tekstur, lalu x cahaya).
// Tangan dan sarung tangan memakai satu tahap, jadi tidak ikut mengkilat.
bool perlu_kilau(uint32_t vfmt) {
    return (vfmt & 1) && (xf[0x1009] & 3) == 1 && xff(0x101C) < 0.02f * 16777216.0f && (xf[0x100E] & 0x783E) == 2
        && (bpreg[0] >> 10 & 15) == 1 && !(bpreg[0] >> 16 & 7) && (bpreg[0xC0] & 0xFFFF) == 0xFFF8 && (bpreg[0xC2] & 0xFFFF) == 0xF0AF
        && !(bpreg[0x41] & 1) && config().kilau;
}
void susun_pipa(GxPipe &p, uint32_t vfmt, uint32_t stride) {
    memset(&p, 0, sizeof p);
    const uint32_t gm = bpreg[0], nkanal = std::min(xf[0x1009] & 3, 2u), ntex = std::min(xf[0x103F] & 15, 8u);
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t v = xf[0x100E + i] & 0x7FFF;
        if ((i & 1) < nkanal) p.spek[i] = v & 2 ? v : v & 1;
    }
    p.spek[4] = nkanal;
    p.spek[5] = ntex;
    const bool dual = (xf[0x1012] & 1) && !post_identitas(ntex);
    for (uint32_t i = 0; i < ntex; i++) {
        p.spek[6 + i] = xf[0x1040 + i] & 0xFF6;
        if (dual) p.spek[14 + i] = xf[0x1050 + i] & 0x13F;
    }
    p.spek[22] = dual;
    p.spek[23] = vfmt;
    const uint32_t ntahap = ((gm >> 10) & 15) + 1, nind = std::min((gm >> 16) & 7, 4u);
    spek_f(p, 32) = ntahap;
    for (uint32_t s = 0; s < ntahap; s++) {
        spek_f(p, 33 + s) = bpreg[0xC0 + 2 * s];
        spek_f(p, 49 + s) = bpreg[0xC1 + 2 * s];
        spek_f(p, 65 + s) = (bpreg[0x28 + s / 2] >> (s & 1 ? 12 : 0)) & 0x3FF;
        spek_f(p, 81 + s) = (bpreg[0xF6 + s / 2] >> (s & 1 ? 14 : 4)) & 0x3FF;
        if (nind) spek_f(p, 99 + s) = bpreg[0x10 + s] & 0x1FFFFF;
    }
    for (int i = 0; i < 4; i++) spek_f(p, 97) |= ((bpreg[0xF6 + 2 * i] & 15) | (bpreg[0xF7 + 2 * i] & 15) << 4) << (8 * i);
    spek_f(p, 98) = (bpreg[0xF3] >> 16) & 255;
    spek_f(p, 115) = nind;
    if (nind) spek_f(p, 116) = bpreg[0x27];
    if (const uint32_t fs = bpreg[0xF1] >> 21 & 7) spek_f(p, 118) = fs | (bpreg[0xF1] >> 20 & 1) << 3;
    // tekstur kedalaman (GXSetZTexture): bit 4-5 operasi, 6-7 jenis, 8-31 bias
    if (const uint32_t zt = bpreg[0xF5] & 15; zt >> 2 & 3) spek_f(p, 118) |= (zt >> 2 & 3) << 4 | (zt & 3) << 6 | (bpreg[0xF4] & 0xFFFFFF) << 8;
    if (g_kilau) {                                 // tahap 2: c2 = 4 x tekstur x kilau; tahap 3: hasil + c2
        p.spek[4] = 2;
        p.spek[1] = 0x222;
        spek_f(p, 32) = 4;
        const uint32_t alfa = 7 << 13 | 7 << 10 | 7 << 7 | 1 << 19 | (bpreg[0xC1] & 15);      // alfa diteruskan apa adanya
        spek_f(p, 35) = 3u << 22 | 2 << 20 | 1 << 19 | 0xF8AF;
        spek_f(p, 36) = 1 << 19 | 0x6FF0;
        spek_f(p, 51) = alfa | 3u << 22;
        spek_f(p, 52) = alfa;
        spek_f(p, 67) = (spek_f(p, 65) & 0x7F) | 1 << 7;
        spek_f(p, 68) = 7 << 7;
    }
    p.vfmt = vfmt;
    p.stride = stride;
    const uint32_t cm = bpreg[0x41];
    const bool alfa_efb = (bpreg[0x43] & 7) == 1;      // hanya format RGBA6 yang menyimpan alfa
    bool tulis = cm >> 3 & 1;
    if (cm >> 11 & 1) p.campur = 1 | 1 << 7;
    else if (cm & 1) p.campur = 1 | (cm >> 8 & 7) << 1 | (cm >> 5 & 7) << 4;
    else if ((cm & 2) && (cm >> 12 & 15) == 5) tulis = false;   // operasi logika "biarkan"
    if (!alfa_efb && (p.campur & 129) == 1) {          // tanpa alfa di EFB, faktor "alfa tujuan" bernilai 1 (dan kebalikannya 0)
        uint32_t a = p.campur >> 1 & 7, b = p.campur >> 4 & 7;
        if (a >= 6) a = a == 6; if (b >= 6) b = b == 6;
        p.campur = 1 | a << 1 | b << 4;
    }
    p.campur |= uint32_t(tulis) << 8 | uint32_t(alfa_efb && (cm >> 4 & 1)) << 9;
    const uint32_t zm = bpreg[0x40];
    if (zm & 1) p.dalam = zm & 31;
}
// Fitur GX yang belum ditiru: dicatat sekali di log, supaya misi yang belum pernah dicoba ketahuan bila memakainya.
void lapor_fitur(const GxPipe &p) {
    static uint32_t sudah;
    auto lapor = [](int n, bool ada, const char *nama) { if (ada && !(sudah >> n & 1)) { sudah |= 1u << n; host_log("[gx] efek belum ditiru: %s (frame %u)", nama, frame_no); } };
    const uint32_t cm = bpreg[0x41], logika = cm >> 12 & 15;
    for (uint32_t i = 0; i < p.spek[5]; i++) {
        const uint32_t jenis = p.spek[6 + i] >> 4 & 7, baris = p.spek[6 + i] >> 7 & 31;
        lapor(0, jenis == 1, "emboss");
        const bool lewat = !jenis && (baris == 2 || ((baris == 3 || baris == 4) && !(p.vfmt & 256)));
        if (lewat && !(sudah >> 1 & 1)) host_log("[gx] koordinat %u dari baris %u, vfmt=%X vat=%08X vcd=%08X", i, baris, p.vfmt, vat_a[0], vcd_lo);
        lapor(1, lewat, "koordinat dari warna/binormal");
    }
    for (uint32_t s = 0; s < p.spek[GX_SPEK_VERT]; s++) {
        const uint32_t ras = p.spek[GX_SPEK_VERT + 65 - 32 + s] >> 7 & 7;
        lapor(2, ras == 5 || ras == 6, "alfa indirect");
    }
    lapor(3, (cm & 2) && !(cm & 1) && logika != 3 && logika != 5, "operasi logika");
    lapor(4, p.spek[GX_SPEK_VERT + 118 - 32] && (bpreg[0xE8] >> 10 & 1), "kabut menurut lebar layar");
    lapor(5, (p.bentuk & 3) == 1 && (bpreg[0x22] & 255) > 8, "garis tebal");
    lapor(6, (p.bentuk & 3) == 2 && (bpreg[0x22] >> 8 & 255) > 8, "titik besar");
}
uint32_t nomor_pipa(const GxPipe &p) {
    for (size_t i = g_build.pipa.size(); i-- > 0;)
        if (g_build.pipa[i] == p) return uint32_t(i);
    lapor_fitur(p);
    g_build.pipa.push_back(p);
    return uint32_t(g_build.pipa.size() - 1);
}
void susun_ikatan(GxPerintah &d, const GxPipe &p) {
    uint32_t pakai = 0;
    const uint32_t ntahap = p.spek[GX_SPEK_VERT], nind = p.spek[GX_SPEK_VERT + 115 - 32], iref = p.spek[GX_SPEK_VERT + 116 - 32];
    for (uint32_t s = 0; s < ntahap; s++) {
        const uint32_t o = p.spek[GX_SPEK_VERT + 65 - 32 + s];
        if (o & 64) pakai |= 1u << (o & 7);
    }
    for (uint32_t i = 0; i < nind; i++) pakai |= 1u << ((iref >> (6 * i)) & 7);
    for (uint32_t m = 0; m < 8; m++) {
        GxBind &b = d.ikat[m];
        b.tex = nullptr;
        b.salinan = 0;
        b.sampler = 0;
        if (!(pakai >> m & 1)) continue;
        b.sampler = sampler_bits(m);
        const uint32_t addr = (tex_reg(0x94, m) & 0xFFFFFF) << 5;
        if (const Salinan *s = from_efb_copy(addr)) { b.salinan = s->kunci; b.sampler &= 0x3F; }
        else b.tex = texture(m);
    }
}
void susun_gunting(int16_t *g) {
    const int ox = int(bpreg[0x59] & 0x3FF) * 2, oy = int((bpreg[0x59] >> 10) & 0x3FF) * 2;
    const int x0 = std::max(0, int(bpreg[0x20] >> 12 & 0x7FF) - ox), y0 = std::max(0, int(bpreg[0x20] & 0x7FF) - oy);
    const int x1 = std::min(GX_WIDTH, int(bpreg[0x21] >> 12 & 0x7FF) - ox + 1), y1 = std::min(GX_HEIGHT, int(bpreg[0x21] & 0x7FF) - oy + 1);
    g[0] = int16_t(x0); g[1] = int16_t(y0);
    g[2] = int16_t(std::max(0, x1 - x0)); g[3] = int16_t(std::max(0, y1 - y0));
}

GxPerintah g_kini;                 // perintah yang sedang diisi; masih bisa disambung bila keadaannya sama
bool g_sambung;
uint32_t g_xf_at, g_tev_at, g_nvertex;
void putus() { g_sambung = false; }
bool sama_keadaan(const GxPerintah &a, const GxPerintah &b) {
    if (a.pipa != b.pipa || a.xf != b.xf || a.tev != b.tev || memcmp(a.gunting, b.gunting, sizeof a.gunting)) return false;
    for (int m = 0; m < 8; m++)
        if (a.ikat[m].tex != b.ikat[m].tex || a.ikat[m].salinan != b.ikat[m].salinan || a.ikat[m].sampler != b.ikat[m].sampler) return false;
    return true;
}

}
#ifndef __SWITCH__
bool g_simTanpaDual;    // driver Vulkan simulasi tidak punya dual source: alfa asli yang disimpan (sim/layar.cpp)
#endif
namespace {
uint32_t bentuk_prim(uint32_t prim) { return prim >= 7 ? 2 : prim >= 5 ? 1 : 0; }

// Awal vertex dibulatkan ke kelipatan ukurannya, sehingga perender cukup sekali memasang buffer dan memakai nomor vertex
uint32_t awal_vertex(uint32_t stride) {
    const size_t n = (g_build.vertex.size() + stride - 1) / stride * stride;
    g_build.vertex.resize(n);
    return uint32_t(n);
}
// Pastikan perintah terakhir cocok dengan keadaan sekarang dan masih muat `count` vertex; bila tidak, mulai yang baru.
void siap_keadaan(uint32_t bentuk, uint32_t count, const Plan &pl) {
    static uint32_t bentuk_lalu, vfmt_lalu, stride_lalu;
    const bool muat = g_sambung && g_nvertex + count <= 65535 && pl.vfmt == vfmt_lalu && pl.stride == stride_lalu;
    if (muat && !ubah_xf && !ubah_bp && bentuk == bentuk_lalu) return;
    if (muat && !ubah_bp && !ubah_xfreg && bentuk == bentuk_lalu) {      // hanya matriks yang berganti (tulang, benda)
        ubah_xf = false;
        const uint32_t at = blok_xf();
        if (at == g_xf_at) return;
        g_xf_at = g_kini.xf = at;
        g_kini.vertex = awal_vertex(pl.stride);
        g_kini.indeks = uint32_t(g_build.indeks.size());
        g_kini.jumlah = 0;
        g_build.perintah.push_back(g_kini);
        g_nvertex = 0;
        return;
    }
    static GxPipe p;
    static GxPerintah lama;
    if (muat) lama = g_kini;
    const bool baru = g_build.perintah.empty() || !g_sambung;
    const bool kilau = perlu_kilau(pl.vfmt);
    if (baru || ubah_xf || kilau != g_kilau) { g_kilau = kilau; g_xf_at = blok_xf(); }
    if (baru || ubah_bp) g_tev_at = blok_tev();
    susun_pipa(p, pl.vfmt, pl.stride);
    p.bentuk = bentuk | (bentuk == 0 ? (bpreg[0] >> 14 & 3) << 4 : 0);
    g_kini.jenis = GX_GAMBAR;
    susun_ikatan(g_kini, p);
    susun_gunting(g_kini.gunting);
    bool alfa_tetap = (bpreg[0x42] >> 8 & 1) && (p.campur >> 9 & 1);
#ifndef __SWITCH__
    if (g_simTanpaDual && (p.campur & 1)) alfa_tetap = false;
#endif
    if (alfa_tetap) {
        // alfa yang disimpan konstanta; bila campurannya memakai alfa asli, alfa itu dikirim lewat keluaran kedua
        const uint32_t s = p.campur >> 1 & 7, t = p.campur >> 4 & 7;
        const bool asli = (p.campur & 1) && !(p.campur >> 7 & 1) && ((s & 6) == 4 || (t & 6) == 4);
        spek_f(p, 117) = asli ? 2 : 1;
        if (asli) p.campur |= 1u << 10;
    }
    g_kini.pipa = nomor_pipa(p);
    g_kini.xf = g_xf_at;
    g_kini.tev = g_tev_at;
    ubah_xf = ubah_xfreg = ubah_bp = false;
    bentuk_lalu = bentuk; vfmt_lalu = pl.vfmt; stride_lalu = pl.stride;
    if (muat && sama_keadaan(g_kini, lama)) return;    // register berubah tetapi hasilnya sama: tetap disambung
    g_kini.vertex = awal_vertex(pl.stride);
    g_kini.indeks = uint32_t(g_build.indeks.size());
    g_kini.jumlah = 0;
    g_build.perintah.push_back(g_kini);
    g_nvertex = 0;
    g_sambung = true;
}
// indeks satu primitif ke daftar segitiga/garis/titik; peta (boleh kosong) = nomor vertex sesudah yang kembar disatukan
uint32_t jumlah_indeks(uint32_t prim, uint32_t count) {
    switch (prim) {
    case 0: case 1: return count / 4 * 6 + (count % 4 == 3 ? 3 : 0);
    case 2: return count / 3 * 3;
    case 3: case 4: return count < 3 ? 0 : (count - 2) * 3;
    case 5: return count / 2 * 2;
    case 6: return count < 2 ? 0 : (count - 1) * 2;
    default: return count;
    }
}
template <class P> void tulis_indeks(uint16_t *o, uint32_t prim, uint32_t count, P peta) {
    auto tiga = [&](uint32_t a, uint32_t b, uint32_t c) { o[0] = peta(a); o[1] = peta(b); o[2] = peta(c); o += 3; };
    switch (prim) {
    case 0: case 1:
        for (uint32_t i = 0; i + 3 < count; i += 4) { tiga(i, i + 1, i + 2); tiga(i, i + 2, i + 3); }
        if (count % 4 == 3) tiga(count - 3, count - 2, count - 1);
        break;
    case 2: for (uint32_t i = 0; i + 2 < count; i += 3) tiga(i, i + 1, i + 2); break;
    case 3: for (uint32_t i = 0; i + 2 < count; i++) i & 1 ? tiga(i + 1, i, i + 2) : tiga(i, i + 1, i + 2); break;
    case 4: for (uint32_t i = 1; i + 1 < count; i++) tiga(0, i, i + 1); break;
    case 5: for (uint32_t i = 0; i + 1 < count; i += 2) { *o++ = peta(i); *o++ = peta(i + 1); } break;
    case 6: for (uint32_t i = 0; i + 1 < count; i++) { *o++ = peta(i); *o++ = peta(i + 1); } break;
    default: for (uint32_t i = 0; i < count; i++) *o++ = peta(i); break;
    }
}

bool g_diKolam;                    // perintah terakhir menunjuk kolam model: gambar berikutnya tidak boleh disambung ke sana
void perintah_baru(uint32_t stride) {   // keadaan sama dengan perintah terakhir, tetapi vertexnya di tempat lain
    g_kini.vertex = awal_vertex(stride);
    g_kini.indeks = uint32_t(g_build.indeks.size());
    g_kini.jumlah = 0;
    g_build.perintah.push_back(g_kini);
    g_nvertex = 0;
}
void siap_gambar(uint32_t bentuk, uint32_t count, const Plan &pl) {
    const size_t n = g_build.perintah.size();
    siap_keadaan(bentuk, count, pl);
    if (g_diKolam && g_build.perintah.size() == n) perintah_baru(pl.stride);
    g_diKolam = false;
}

void draw(uint8_t op, const uint8_t *data, uint32_t count, uint32_t vsize) {
    const uint32_t prim = (op >> 3) & 7, bentuk = bentuk_prim(prim);
    if (!count || (bentuk == 0 && ((bpreg[0] >> 14 & 3) == 3 || count < 3))) return;
    if (op == 0x98 && count == 8) {    // __GXSendFlushPrim: delapan vertex nol untuk membilas pipa GPU, tidak menggambar apa pun
        uint32_t i = 0;
        while (i < count * vsize && !data[i]) i++;
        if (i == count * vsize) return;
    }
    const Plan &pl = plan_vertex(op & 7);
    siap_gambar(bentuk, count, pl);
    const uint32_t dasar = g_nvertex, n = jumlah_indeks(prim, count);
    tulis_vertex(pl, data, count, vsize);
    g_nvertex += count;
    const size_t awal = g_build.indeks.size();
    g_build.indeks.resize(awal + n);
    tulis_indeks(g_build.indeks.data() + awal, prim, count, [dasar](uint32_t i) { return uint16_t(dasar + i); });
    g_build.perintah.back().jumlah += n;
}

// ---------------- model yang tidak berubah ----------------
// Primitif berurutan di dalam display list diurai sekali, vertex kembarnya disatukan, lalu dipakai ulang selama isi
// display list dan larik sumbernya sama. Kalau hanya lariknya yang berubah, susunannya tetap dipakai. Isi diperiksa per blok 512 byte; hasil periksa berlaku sampai game
// menyatakan data vertex berubah (perintah 0x48) atau frame selesai.
struct Rentang { const uint8_t *p; uint32_t len; uint64_t sidik; };
struct Simpanan {
    uint32_t len = 0, nvertex = 0, dipakai = 0, meleset = 0, masa = 0, tenang = 0;
    uint64_t draws = 0, asal = 0;
    std::vector<Rentang> rentang;      // [0] = display list-nya sendiri, sisanya larik yang dibaca
    std::vector<uint8_t> unik;         // vertex mentah (indeks larik) tanpa kembaran, untuk mengisi ulang `vertex`
    std::vector<uint8_t> vertex;       // kosong = model yang digerakkan CPU: diisi ulang dari larik tiap digambar
    std::vector<uint16_t> indeks;
    uint32_t kolam_v = 0, kolam_i = 0, kolam_sah = 0;  // letak di kolam model; kolam_sah = giliran bagiannya, 0 = tidak ada
};
// Model yang isinya 32 kali berturut-turut sama (jalan, gedung, senjata) cukup diperiksa tiap 4 frame, bergiliran
bool tak_perlu_periksa(const Simpanan &s) { return s.tenang >= 32 && s.meleset == 0 && ((frame_no + s.nvertex) & 3) && !s.vertex.empty(); }
// Kolam model (g_kolamGpu): vertex dan indeks model tetap ditaruh sekali, lalu hanya ditunjuk, bukan disalin dua kali tiap frame.
// Diisi berurutan bagian demi bagian. Bagian berikutnya selalu sudah dikosongkan lebih dulu, dan baru diisi sesudah GPU pasti
// selesai membacanya; model yang tadinya di sana disalin seperti biasa atau pindah ke bagian yang sedang diisi.
struct { uint32_t kini, isi, giliran[KOLAM_BAGI], kosong_sejak[KOLAM_BAGI], nomor; } g_kolam;
bool kolam_ada(const Simpanan &s) { return s.kolam_sah && g_kolam.giliran[s.kolam_v / KOLAM_BAGIAN] == s.kolam_sah; }
bool kolam_taruh(Simpanan &s, uint32_t stride) {
    if (!g_kolamGpu) return false;
    auto &k = g_kolam;
    if (!k.nomor) { k.nomor = 1; for (uint32_t &g : k.giliran) g = k.nomor++; }
    const size_t nv = size_t(s.nvertex) * stride, ni = s.indeks.size() * 2;
    if (nv + ni + stride > KOLAM_BAGIAN / 8) return false;
    for (int kali = 0;; kali++) {
        const uint32_t dasar = k.kini * KOLAM_BAGIAN, v = (dasar + k.isi + stride - 1) / stride * stride, i = uint32_t((v + nv + 3) & ~size_t(3));
        if (i + ni <= dasar + KOLAM_BAGIAN) {
            memcpy(g_kolamGpu + v, s.vertex.data(), nv);
            memcpy(g_kolamGpu + i, s.indeks.data(), ni);
            s.kolam_v = v; s.kolam_i = i; s.kolam_sah = k.giliran[k.kini];
            k.isi = uint32_t(i + ni - dasar);
            return true;
        }
        const uint32_t lanjut = (k.kini + 1) % KOLAM_BAGI, sesudah = (lanjut + 1) % KOLAM_BAGI;
        if (kali || frame_no - k.kosong_sejak[lanjut] < 8) return false;
        k.kini = lanjut; k.isi = 0;
        k.giliran[sesudah] = k.nomor++;
        k.kosong_sejak[sesudah] = frame_no;
    }
}
std::unordered_map<uint64_t, Simpanan> g_simpanan;
size_t g_simpanan_byte;
uint32_t g_masa = 1;               // naik saat hasil periksa blok harus diulang
// Deretan yang baru terlihat. Baru disimpan (mahal: kembarannya dicari) sesudah isinya tiga kali sama; yang ditulis ulang
// game tiap frame (jejak pedang, percikan) tidak pernah sampai ke sana dan selalu lewat deret_langsung.
struct Calon { uint64_t kunci, sidik; int32_t sama; } g_calon[4096];

uint64_t sidik_blok(const uint8_t *p) {
    static struct { const uint8_t *p; uint32_t masa; uint64_t v; } memo[8192];
    auto &m = memo[(uintptr_t(p) >> 9) * 0x9E3779B1u >> 7 & 8191];
    if (m.p == p && m.masa == g_masa) return m.v;
    m.p = p; m.masa = g_masa;
    return m.v = hash_bytes(0xCBF29CE484222325ull, p, 512);
}
uint64_t sidik_rentang(const uint8_t *p, uint32_t len) {   // blok rata 512; RAM game selalu kelipatan 512
    const uint8_t *a = reinterpret_cast<const uint8_t *>(uintptr_t(p) & ~uintptr_t(511)), *z = p + len;
    uint64_t h = 0;
    for (; a < z; a += 512) { h = (h ^ sidik_blok(a)) * 0x9E3779B97F4A7C15ull; h ^= h >> 32; }
    return h;
}
bool urai_simpanan(Simpanan &s, const uint8_t *p, size_t len, uint32_t f, const Plan &pl, uint32_t vsize) {
    std::vector<uint8_t> &unik = s.unik;
    static std::vector<int32_t> meja;
    static std::vector<uint16_t> peta;
    size_t at = 0, akhir = 0, total = 0;
    s.draws = s.asal = 0;
    while (at < len) {
        if (!p[at]) { at++; continue; }
        if (p[at] < 0x80 || p[at] >= 0xA8 || (p[at] & 7u) != f || at + 3 > len) break;
        const uint32_t count = be16(p + at + 1);
        if (at + 3 + size_t(count) * vsize > len) break;
        at += 3 + size_t(count) * vsize;
        akhir = at;
        total += count;
        s.draws++;
    }
    s.len = uint32_t(akhir);
    s.asal = total;
    if (total < 24 || total > 200000 || !vsize) return false;
    size_t besar = 64;
    while (besar < total * 2) besar *= 2;
    meja.assign(besar, -1);
    unik.clear();
    s.indeks.clear();
    uint32_t n = 0;
    for (at = 0; at < akhir;) {
        if (!p[at]) { at++; continue; }
        const uint32_t prim = p[at] >> 3 & 7, count = be16(p + at + 1);
        const uint8_t *v = p + at + 3;
        peta.resize(count);
        for (uint32_t i = 0; i < count; i++, v += vsize) {
            uint64_t h = hash_bytes(0x9E3779B97F4A7C15ull, v, vsize);
            size_t k = (h ^ h >> 32) & (besar - 1);
            while (meja[k] >= 0 && memcmp(unik.data() + size_t(meja[k]) * vsize, v, vsize)) k = (k + 1) & (besar - 1);
            if (meja[k] < 0) { if (n >= 65535) return false; meja[k] = int32_t(n++); unik.insert(unik.end(), v, v + vsize); }
            peta[i] = uint16_t(meja[k]);
        }
        const size_t awal = s.indeks.size();
        s.indeks.resize(awal + jumlah_indeks(prim, count));
        tulis_indeks(s.indeks.data() + awal, prim, count, [&](uint32_t i) { return peta[i]; });
        at += 3 + size_t(count) * vsize;
    }
    // rentang larik yang dibaca
    s.rentang.clear();
    s.rentang.push_back({p, s.len, 0});
    bool sah = true;
    auto larik = [&](const Attr &x) {
        if (x.mode < 2) return;
        uint32_t lo = ~0u, hi = 0;
        for (uint32_t i = 0; i < n; i++) {
            const uint8_t *q = unik.data() + size_t(i) * vsize + x.at;
            const uint32_t k = x.mode == 3 ? be16(q) : *q;
            lo = std::min(lo, k); hi = std::max(hi, k);
        }
        if (uint64_t(hi) * x.stride + x.size > x.limit) { sah = false; return; }
        s.rentang.push_back({x.base + size_t(lo) * x.stride, (hi - lo) * x.stride + x.size, 0});
    };
    larik(pl.pos); larik(pl.nrm); larik(pl.col[0]); larik(pl.col[1]);
    for (const Attr &x : pl.uv) larik(x);
    for (const Attr &x : pl.garis) larik(x);
    if (!sah) return false;
    for (Rentang &x : s.rentang) x.sidik = sidik_rentang(x.p, x.len);
    s.nvertex = n;
    s.vertex.resize(size_t(n) * pl.stride);
    tulis_vertex_ke(pl, unik.data(), n, vsize, s.vertex.data());
    return true;
}
size_t isi_simpanan(const Simpanan &s) { return s.vertex.capacity() + s.unik.capacity(); }
// Primitif segitiga berurutan yang utuh dan berformat sama mulai dari `p`
struct Deretan { size_t len; uint32_t vertex, primitif; };
Deretan ukur_deret(const uint8_t *p, size_t len, uint32_t f, uint32_t vsize) {
    Deretan d{};
    for (size_t at = 0; at < len;) {
        if (!p[at]) { at++; continue; }
        if (p[at] < 0x80 || p[at] >= 0xA8 || (p[at] & 7u) != f || at + 3 > len) break;
        const uint32_t count = be16(p + at + 1);
        if (at + 3 + size_t(count) * vsize > len) break;
        if (!dl_depth && p[at] == 0x98 && count == 8) break;      // mungkin pembilas pipa GPU: diperiksa di draw()
        at += 3 + size_t(count) * vsize;
        d.len = at; d.vertex += count; d.primitif++;
    }
    return d;
}
// Seluruh deretan sekaligus, tanpa disimpan: vertexnya dirapatkan dulu supaya tiap atribut diurai dalam satu putaran.
void deret_langsung(const uint8_t *p, const Deretan &d, const Plan &pl, uint32_t vsize) {
    static Tampung<uint8_t> rapat;
    siap_gambar(0, d.vertex, pl);
    rapat.resize(size_t(d.vertex) * vsize);
    uint32_t dasar = g_nvertex, n = 0;
    uint8_t *ke = rapat.data();
    for (size_t at = 0; at < d.len;) {
        if (!p[at]) { at++; continue; }
        const uint32_t prim = p[at] >> 3 & 7, count = be16(p + at + 1);
        const size_t besar = size_t(count) * vsize, awal = g_build.indeks.size();
        memcpy(ke, p + at + 3, besar);
        ke += besar;
        const uint32_t m = jumlah_indeks(prim, count);
        g_build.indeks.resize(awal + m);
        tulis_indeks(g_build.indeks.data() + awal, prim, count, [dasar](uint32_t i) { return uint16_t(dasar + i); });
        dasar += count; n += m;
        at += 3 + besar;
    }
    tulis_vertex(pl, rapat.data(), d.vertex, vsize);
    g_nvertex += d.vertex;
    g_build.perintah.back().jumlah += n;
    st.draws += d.primitif;
    st.vertices += d.vertex;
}
// Gambar deretan primitif di `p`; hasil = byte yang sudah dikerjakan, 0 = kerjakan lewat jalur biasa.
size_t deret(const uint8_t *p, size_t len) {
    const uint32_t f = p[0] & 7;
    if (p[0] >= 0xA8 || (bpreg[0] >> 14 & 3) == 3) return 0;
    const Plan &pl = plan_vertex(f);
    const uint32_t vsize = vertex_size_cepat(f);
    uint64_t kunci = 0;
    Simpanan *ada = nullptr;
    if (dl_depth) {
        kunci = (uint64_t(uintptr_t(p)) * 0x9E3779B97F4A7C15ull) ^ pl.sidik ^ uint64_t(len) << 40;
        if (pl.nmtx) kunci ^= (uint64_t(xf[0x1019]) << 32 | xf[0x1018]) * 0xD6E8FEB86659FD93ull;
        const auto it = g_simpanan.find(kunci);
        if (it != g_simpanan.end()) {
            Simpanan &s = it->second;
            if (s.masa == g_masa || tak_perlu_periksa(s) || sidik_rentang(s.rentang[0].p, s.rentang[0].len) == s.rentang[0].sidik) ada = &s;
            else { g_simpanan_byte -= isi_simpanan(s); g_simpanan.erase(it); }
        }
    }
    if (!ada) {
        const Deretan d = vsize ? ukur_deret(p, len, f, vsize) : Deretan{};
        if (!d.len || d.vertex > 65535) return 0;
        if (dl_depth && d.vertex >= 24) {
            Calon &c = g_calon[(kunci ^ kunci >> 32) & 4095];
            const uint64_t h = sidik_rentang(p, uint32_t(d.len));
            if (c.kunci != kunci || c.sidik != h) c = {kunci, h, 0};
            else if (++c.sama >= 3) {
                Simpanan &s = g_simpanan[kunci];
                const uint64_t t0 = host_us();
                if (urai_simpanan(s, p, len, f, pl, vsize)) { ada = &s; g_simpanan_byte += isi_simpanan(s); s.masa = g_masa; }
                else { g_simpanan.erase(kunci); c.sama = -600; }
                g_lonjak.model += host_us() - t0;
                g_lonjak.n_model++;
            }
        }
        if (!ada) {
            if (d.primitif == 1) return 0;
            deret_langsung(p, d, pl, vsize);
            return d.len;
        }
    }
    Simpanan &s = *ada;
    s.dipakai = frame_no;
    if (s.masa != g_masa && tak_perlu_periksa(s)) s.masa = g_masa;
    if (s.masa != g_masa) {
        // Model yang digerakkan CPU: susunannya tetap, hanya isi lariknya yang baru. Cukup vertexnya yang diisi ulang;
        // sesudah tiga kali berturut-turut lariknya tidak diperiksa lagi (dicoba lagi tiap 128 frame).
        if (s.meleset >= 3 && ((frame_no + s.nvertex) & 127) == 0) s.meleset = 2;
        if (s.meleset < 3) {
            bool beda = false;
            for (size_t i = 1; i < s.rentang.size(); i++) {
                Rentang &x = s.rentang[i];
                const uint64_t h = sidik_rentang(x.p, x.len);
                if (h != x.sidik) { x.sidik = h; beda = true; }
            }
            if (beda) s.kolam_sah = 0;
            s.meleset = beda ? s.meleset + 1 : 0;
            s.tenang = beda ? 0 : s.tenang + 1;
            if (s.meleset >= 3) s.vertex.clear();
            else if (beda || s.vertex.empty()) {
                s.vertex.resize(size_t(s.nvertex) * pl.stride);
                tulis_vertex_ke(pl, s.unik.data(), s.nvertex, vsize, s.vertex.data());
            }
        }
        s.masa = g_masa;
    }
    st.draws += s.draws;
    st.vertices += s.asal;
    if (s.tenang >= 8 && s.meleset == 0 && size_t(s.nvertex) * pl.stride >= 1024 && (kolam_ada(s) || kolam_taruh(s, pl.stride))) {
        const size_t sebelum = g_build.perintah.size();
        siap_keadaan(0, 0, pl);
        if (g_build.perintah.size() == sebelum && g_build.perintah.back().jumlah) g_build.perintah.push_back(g_kini);
        GxPerintah &q = g_build.perintah.back();
        q.tetap = true;
        q.vertex = s.kolam_v; q.indeks = s.kolam_i / 2; q.jumlah = uint32_t(s.indeks.size());
        g_diKolam = true;
        return s.len;
    }
    siap_gambar(0, s.nvertex, pl);
    const uint32_t dasar = g_nvertex;
    const size_t av = g_build.vertex.size(), ai = g_build.indeks.size(), n = s.indeks.size();
    const size_t nv = size_t(s.nvertex) * pl.stride;
    g_build.vertex.resize(av + nv);
    if (s.meleset < 3) memcpy(g_build.vertex.data() + av, s.vertex.data(), nv);
    else tulis_vertex_ke(pl, s.unik.data(), s.nvertex, vsize, g_build.vertex.data() + av);
    g_build.indeks.resize(ai + n);
    uint16_t *o = g_build.indeks.data() + ai;
    const uint16_t *q = s.indeks.data();
    for (size_t i = 0; i < n; i++) o[i] = uint16_t(q[i] + dasar);
    g_nvertex += s.nvertex;
    g_build.perintah.back().jumlah += uint32_t(n);
    return s.len;
}
// Buang yang lama tidak dipakai, dicicil sedikit tiap frame: memeriksa semuanya sekaligus membuat satu frame macet
void simpanan_rapikan() {
    static size_t ember;
    const size_t banyak = g_simpanan.bucket_count();
    const bool penuh = g_simpanan_byte >= (48u << 20);
    const uint32_t batas = penuh ? 30 : 300;
    uint64_t buang[32];
    int n = 0;
    for (size_t k = std::min<size_t>(banyak, banyak / (penuh ? 16 : 128) + 1); k && n < 32; k--) {
        if (ember >= banyak) ember = 0;
        for (auto it = g_simpanan.begin(ember); it != g_simpanan.end(ember) && n < 32; ++it)
            if (frame_no - it->second.dipakai > batas) buang[n++] = it->first;
        ember++;
    }
    for (int i = 0; i < n; i++) {
        const auto it = g_simpanan.find(buang[i]);
        g_simpanan_byte -= isi_simpanan(it->second);
        g_simpanan.erase(it);
    }
}

// ---------------- salinan EFB dan akhir frame ----------------
void daerah(int16_t *a) {
    a[0] = int16_t(bpreg[0x49] & 0x3FF); a[1] = int16_t(bpreg[0x49] >> 10 & 0x3FF);
    a[2] = int16_t((bpreg[0x4A] & 0x3FF) + 1); a[3] = int16_t((bpreg[0x4A] >> 10 & 0x3FF) + 1);
}
// Frame yang datang 4 penyegaran atau lebih sesudah frame sebelumnya: catat waktunya habis di mana
void catat_lonjak(uint64_t kini, uint64_t tunggu_gpu, size_t perintah) {
    static uint64_t lalu;
    static int kali;
    Lonjak &l = g_lonjak;
    l.urai += kini - tunggu_gpu - l.mulai;
    const uint64_t tidur = g_perf[PERF_WAIT];
#ifdef __SWITCH__
    const uint64_t berat = 50000;
#else
    static const uint64_t berat = getenv("SIM_BERAT") ? atoi(getenv("SIM_BERAT")) : 50000;   // mikrodetik
#endif
    if (lalu && (kini - lalu >= 60000 || l.urai >= berat) && kali < 600) {
        kali++;
        host_log("[lonjak] frame=%u jarak=%llu ms: urai=%llu (tekstur %llu/%u, model %llu/%u, %u KB, %u perintah) tunggu_gpu=%llu game_tidur=%llu", frame_no,
                 (unsigned long long)(kini - lalu) / 1000, (unsigned long long)l.urai / 1000, (unsigned long long)l.tekstur / 1000, l.n_tekstur,
                 (unsigned long long)l.model / 1000, l.n_model, l.byte >> 10, unsigned(perintah), (unsigned long long)tunggu_gpu / 1000, (unsigned long long)(tidur - l.tunggu_game) / 1000);
    }
    lalu = kini;
    l = Lonjak{};
    l.mulai = kini;
    l.tunggu_game = tidur;
}
void terbitkan() {
    pthread_mutex_lock(&front_lock);
    // semua frame ditampilkan: salinan EFB frame ini bisa dipakai frame berikutnya
    const uint64_t t0 = host_us();
    while (g_has_ready) pthread_cond_wait(&front_cond, &front_lock);
    const uint64_t t1 = host_us();
    g_tunggu_layar += t1 - t0;
    const size_t banyak = g_build.perintah.size();
    std::swap(g_ready, g_build);
    g_has_ready = true;
    pthread_mutex_unlock(&front_lock);
    catat_lonjak(t1, t1 - t0, banyak);
    g_build.bersih();
    g_xf_lalu = g_tev_lalu = {};
    putus();
    frame_no++;
    g_masa++;
    tex_rapikan();
    simpanan_rapikan();
    ubah_xf = ubah_xfreg = ubah_bp = true;
}
void salin_efb(uint32_t data) {
    putus();
    GxPerintah d{};
    daerah(d.asal);
    const bool xfb = data >> 14 & 1;
    if (xfb) d.jenis = GX_TAMPIL;
    else {
        const uint32_t f = (data >> 3) & 15, addr = (bpreg[0x4B] & 0xFFFFFF) << 5, format = (f >> 1) | (f & 1) << 3;
        const bool separuh = data >> 9 & 1;
        d.jenis = GX_SALIN;
        d.kunci = (addr >> 5) + 1;
        d.format = format | (data >> 15 & 1) << 4 | uint32_t((bpreg[0x43] & 7) == 3) << 5;
        // EFB tanpa alfa (bukan RGBA6): alfa salinannya terbaca 1, sama dengan salinan RGB (format 4 di shader salin)
        if ((bpreg[0x43] & 7) != 1 && (d.format == 5 || d.format == 6)) d.format = 4;
        d.w = int16_t(d.asal[2] >> separuh);
        d.h = int16_t(d.asal[3] >> separuh);
        if (d.w < 1) d.w = 1;
        if (d.h < 1) d.h = 1;
        efb_copies[addr] = {d.kunci, efb_stamp(addr), d.w, d.h};
        ubah_bp = true;            // tekstur yang sedang terpasang bisa berubah arti
        static std::map<uint64_t, bool> sudah;
        if (sudah.size() < 100 && sudah.emplace(uint64_t(addr) << 32 | uint32_t(d.w) << 16 | uint32_t(d.h) << 6 | d.format, true).second) host_log("[gx] salinan EFB %d,%d %dx%d -> 0x%08X %dx%d format %u", d.asal[0], d.asal[1], d.asal[2], d.asal[3], addr, d.w, d.h, d.format);
    }
    g_build.perintah.push_back(d);
    if (data >> 11 & 1) {          // hapus sesudah menyalin
        const uint32_t cm = bpreg[0x41], ar = bpreg[0x4F], gb = bpreg[0x50];
        const bool alfa_efb = (bpreg[0x43] & 7) == 1;
        d.jenis = GX_HAPUS;
        d.bagian = (cm >> 3 & 1) | (cm >> 4 & 1) << 1 | (bpreg[0x40] >> 4 & 1) << 2;
        if (!alfa_efb) d.bagian |= (d.bagian & 1) << 1;
        d.warna = rgba(ar & 255, gb >> 8 & 255, gb & 255, alfa_efb ? ar >> 8 & 255 : 255);
        d.kedalaman = float(bpreg[0x51] & 0xFFFFFF) / 16777215.0f;
        if (d.bagian) g_build.perintah.push_back(d);
    }
    if (xfb) terbitkan();
}
void draw_reset() {
    memset(xf, 0, sizeof xf); memset(tevraw, 0, sizeof tevraw); memset(tlut, 0, sizeof tlut);
    memset(arr_base, 0, sizeof arr_base); memset(arr_stride, 0, sizeof arr_stride); memset(g_plan, 0, sizeof g_plan);
    textures.clear(); efb_copies.clear(); g_build.bersih();
    g_xf_lalu = g_tev_lalu = {};
    putus();
}
