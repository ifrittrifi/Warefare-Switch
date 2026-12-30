// Pendukung kode hasil tools/terjemah_sim.py: panggilan tidak langsung, register khusus, jam.
#include "ppc.h"
#include "host.h"
#include <vector>

struct RegEntry { uint32_t address; void (*fn)(CpuContext *); };
extern const RegEntry g_regTable[];
extern const uint32_t g_regCount;
extern "C" void mw3_lc_dma(uint32_t, uint32_t);
void sim_tumpukan(const char *);

static void (**isi_tabel())(CpuContext *) {
    static std::vector<void (*)(CpuContext *)> t(0x700000 / 4);   // 80000000..80700000: main.dol dan modul
    for (uint32_t i = 0; i < g_regCount; i++) t[(g_regTable[i].address - 0x80000000u) / 4] = g_regTable[i].fn;
    return t.data();
}
static void (**const g_tabel)(CpuContext *) = isi_tabel();
extern "C" bool mw3_tafsir(uint32_t, CpuContext *);
static u32 g_tafsirKe;
static void tafsir(CpuContext *c) {
    const u32 a = g_tafsirKe;
    if (mw3_tafsir(a, c)) return;
    host_log("[fatal] panggilan ke 0x%08X yang bukan awal fungsi (lr=0x%08X r3=0x%08X)", a, c->lr, c->gpr[3]);
    guest_status(); sim_tumpukan("fatal"); host_guest_halt();
}
static void (*cari(CpuContext *, u32 a))(CpuContext *) {
    const u32 i = (a - 0x80000000u) / 4;
    if (i < 0x700000 / 4 && !(a & 3) && g_tabel[i]) return g_tabel[i];
    g_tafsirKe = a;
    return tafsir;
}
void sim_lompat(CpuContext *c, u32 a) { cari(c, a)(c); }
void sim_ekor(CpuContext *c) { void (*f)(CpuContext *) = cari(c, c->ctr); [[clang::musttail]] return f(c); }
extern "C" [[noreturn]] void sim_henti(CpuContext *c, u32 pc, const char *sebab) {
    host_log("[fatal] %s di 0x%08X (lr=0x%08X)", sebab, pc, c->lr);
    guest_status(); sim_tumpukan("fatal"); host_guest_halt();
}
u64 sim_tb() { return host_us() * 243 / 4; }   // 60,75 MHz

static u32 g_spr[1024];
u32 sim_spr(CpuContext *c, u32 n) {
    if (n >= 912 && n < 920) return c->gqr[n - 912];
    switch (n) {
        case 920: return c->hid2;
        case 268: return (u32)sim_tb();
        case 269: return (u32)(sim_tb() >> 32);
        case 287: return 0x00087102;   // PVR Broadway
    }
    return g_spr[n];
}
void sim_mtspr(CpuContext *c, u32 n, u32 v) {
    if (n >= 912 && n < 920) { c->gqr[n - 912] = v; return; }
    if (n == 920) c->hid2 = v;
    if (n == 1017) v &= ~0x400u;       // L2CR: pembatalan cache langsung selesai
    if (n == 923) { mw3_lc_dma(g_spr[922], v); v &= ~2u; }
    g_spr[n] = v;
}
