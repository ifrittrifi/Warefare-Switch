// Sinyal layar (retrace 60 Hz). Tidak ada interupsi, jadi disuntikkan saat penjadwal game menganggur:
// loop idle di SelectThread hanya membaca RunQueueBits berulang-ulang (terdeteksi di memory.cpp).
// Disertakan dari guest.cpp.
#include <unistd.h>

extern "C" void func_800B5F10(CpuContext *);   // SelectThread

static uint64_t g_retraceNanti;   // jadwal retrace berikutnya
static uint64_t g_muatSampai;     // sedang memuat berkas: cadangan suara diperbesar
static bool g_dalamSela;          // sedang di dalam "interupsi": tidak saling menyela

static void retrace(CpuContext *c) {
    static int ticks;
    g_retraceNanti += 16667;
    gx_flush();   // jangan sampai sisa frame tertahan di penampung
    const uint32_t count = MemoryInline::Read32Slow(kRetraceCount) + 1;
    MemoryInline::Write32Slow(kRetraceCount, count);
    g_retrace++;
    // __VIRetraceHandler: penampung layar yang di-VIFlush mulai tampil. Game menunggu ini sebelum menulis penampung lain
    // (VIAdvanceFrame); tanpa ini frame tidak dibatasi 60 fps
    MemoryInline::Write32Slow(kFlushFlag, 0);
#ifndef __SWITCH__   // hanya simulasi: di Switch rincian berkala ini membengkakkan log dan menambah tulisan ke SD
    // tiap 5 detik: di mana tiap thread menunggu
    if (g_retrace % 300 == 0) thread_report(c->gpr[1]);
#endif
    ios_reply(c, MemoryInline::Read32Slow(kPreRetrace), count, 0);   // callback pre-retrace
    ios_reply(c, MemoryInline::Read32Slow(kPostRetrace), count, 0);   // callback post-retrace
    ios_reply(c, kOSWakeupThread, kRetraceQueue, 0);                       // OSWakeupThread(antrean VI)
    if (MemoryInline::Read32Slow(kRunQueueBits)) ticks = 0;
    else if (++ticks == 600) host_log("[vi] semua thread menunggu sesuatu selain layar");
}

// Kerjakan yang sudah waktunya. tidur = game menganggur: boleh menunggu jadwal berikutnya.
static void layani(CpuContext *c, bool tidur) {
    static int ax_budget = 12;   // frame suara yang boleh mendahului retrace yang sudah terlambat
    alarm_tick(c);
    gx_selesai_antar(c);
    // antar callback disc dan NAND dulu; bila jadwal retrace belum tiba, tidak perlu menunggu
    int delivered = 0;
    while (delivered < 8 && (dvd_deliver(c) || nand_deliver(c))) delivered++;
    if (delivered && host_us() < g_retraceNanti) return;
    const uint64_t now = host_us();
    // suara mengikuti pemutarnya: frame AX dibuat selama cadangan belum 100 ms (200 ms selagi memuat berkas). Satu panggilan
    // hanya satu frame, agar thread suara yang dibangunkan sempat bekerja sebelum frame berikutnya
    const int cadangan = host_audio_level();
    // selagi pencampur masih mengerjakan frame sebelumnya, game terus jalan dan frame berikutnya dibuat pada kesempatan berikutnya,
    // kecuali game memang menganggur atau cadangannya menipis
    const bool need_audio = ax_ready() && cadangan < (now < g_muatSampai ? 6400 : 3200) && (tidur || cadangan < 1600 || !ax_sibuk());
    if (!g_retraceNanti) g_retraceNanti = now;
    if (now < g_retraceNanti) {
        if (need_audio) { suara_frame(c); return; }
        if (!tidur) return;
        const uint64_t until = std::min<uint64_t>(g_retraceNanti, now + alarm_jeda(c, gx_selesai_belum() || dvd_antre() ? 250 : 2000));
        if (until <= now) return;
        usleep(until - now);
        g_perf[PERF_WAIT] += until - now;
        if (until != g_retraceNanti) return;
    } else {
        if (need_audio && ax_budget > 0) { ax_budget--; suara_frame(c); return; }
        if (now > g_retraceNanti + 4 * 16667) g_retraceNanti = now - 4 * 16667;   // utang maksimal 4
    }
    ax_budget = 12;
    retrace(c);
}

extern "C" void guest_idle_tick(void) {
    if (g_dalamSela) return;
    g_dalamSela = true;
    layani(&g_cpu, true);
    g_dalamSela = false;
}

// Game tidak selalu menganggur: ada kode yang berputar menunggu tanpa pernah tidur, padahal yang ditunggu dikerjakan
// thread lain yang dibangunkan retrace. Di Wii interupsi menyela kapan saja; di sini saat
// interupsi dinyalakan lagi (hooks.inc). Seperti penangan interupsi asli, penjadwal ditahan selama callback
// berjalan, lalu thread dipilih ulang sesudahnya.
static void sela(CpuContext *c) {
    static uint64_t nanti;
    if (g_dalamSela || !(c->msr & 0x8000)) return;
    const uint64_t now = host_us();
    if (now < nanti) return;
    if (static_cast<int32_t>(MemoryInline::Read32Slow(kReschedule)) > 0) return;
    const uint32_t thread = MemoryInline::Read32Slow(0x800000E4u);
    if (!thread || MemoryInline::Read32Slow(0x800000D4u) != thread) return;   // sedang di konteks lain
    g_dalamSela = true;
    const CpuContext saved = *c;
    c->msr &= ~0x8000u;
    MemoryInline::Write32Slow(kReschedule, 1);
    layani(c, false);
    // satu panggilan hanya melayani satu hal; selama masih tertinggal, kesempatan berikutnya langsung dipakai
    const uint64_t kini = host_us();
    nanti = kini >= g_retraceNanti || (ax_ready() && host_audio_level() < 1600) ? kini : kini + 1000;
    MemoryInline::Write32Slow(kReschedule, 0);
    g_dalamSela = false;
    if (MemoryInline::Read32Slow(kRunQueueHint)) {
        c->gpr[3] = 0;
        c->lr = 0;
        func_800B5F10(c);   // SelectThread
    }
    *c = saved;
}
