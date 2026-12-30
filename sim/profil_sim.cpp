// Profil CPU simulasi: tiap 1 ms waktu CPU proses, alamat instruksi thread yang sedang berjalan dicatat.
// Hasil: SIM_DIR/profil.txt (jumlah, thread, alamat relatif), dibaca tools/baca_profil.py.
#include <dlfcn.h>
#include <link.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <sys/syscall.h>
#include <sys/time.h>
#include <ucontext.h>
#include <unistd.h>
#include <map>

static struct { uint32_t tid; uintptr_t pc, atas; } g_s[1 << 20];
static volatile uint32_t g_n;
static uintptr_t g_dasar;
static void catat(int, siginfo_t *, void *u) {
    const uint32_t i = __atomic_fetch_add(&g_n, 1, __ATOMIC_RELAXED);
    if (i >= 1 << 20) return;
    const auto &r = static_cast<ucontext_t *>(u)->uc_mcontext.gregs;
    g_s[i] = {(uint32_t)syscall(SYS_gettid), (uintptr_t)r[REG_RIP], *(uintptr_t *)r[REG_RSP]};
}
void profil_mulai() {
    dl_iterate_phdr([](dl_phdr_info *i, size_t, void *) { if (!g_dasar) g_dasar = i->dlpi_addr; return 1; }, nullptr);
    struct sigaction sa{}; sa.sa_sigaction = catat; sa.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK;
    sigaction(SIGPROF, &sa, nullptr);
    g_n = 0;
    const itimerval t{{0, 1000}, {0, 1000}};
    setitimer(ITIMER_PROF, &t, nullptr);
}
void profil_tulis() {
    const itimerval t{}; setitimer(ITIMER_PROF, &t, nullptr);
    const std::string p = std::string(getenv("SIM_DIR") ? getenv("SIM_DIR") : ".") + "/profil.txt";
    FILE *f = fopen(p.c_str(), "w");
    if (!f) return;
    std::map<std::pair<uint32_t, uintptr_t>, uint32_t> h;
    for (uint32_t i = 0; i < g_n && i < 1 << 20; i++) h[{g_s[i].tid, g_s[i].pc - g_dasar}]++;
    for (const auto &[k, n] : h) {
        Dl_info i{};   // alamat di pustaka: tulis namanya juga
        const bool luar = dladdr((void *)(k.second + g_dasar), &i) && (uintptr_t)i.dli_fbase != g_dasar;
        fprintf(f, "%u %u %lx%s%s\n", n, k.first, (unsigned long)k.second, luar ? " " : "", luar ? (i.dli_sname ? i.dli_sname : i.dli_fname) : "");
    }
    fclose(f);
}
