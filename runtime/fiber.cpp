// Thread game bergantian di satu thread host: berpindah = menukar tumpukan dan register yang wajib dipertahankan (puluhan
// nanodetik). Dulu tiap thread game punya thread host sendiri yang saling membangunkan lewat kernel; game berpindah ribuan kali
// per detik (server, suara, animasi), sehingga seperempat waktu CPU-nya habis di situ.
#include "fiber.h"
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <malloc.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

struct Fiber {
    void *sp;
    void (*fn)(void *);
    void *arg;
};
pthread_t g_fiberRunning;   // dipakai simulasi untuk mengambil sampel thread yang aktif
#ifdef __SWITCH__
volatile uint32_t g_fiberHandle;   // handle thread host yang menjalankan game (untuk profil)
#endif

extern "C" void mw3_fiber_tukar(void **sp_lama, void *sp_baru);
extern "C" void mw3_fiber_awal(void);
extern "C" __attribute__((used)) void mw3_fiber_jalan(Fiber *f) { f->fn(f->arg); abort(); }   // thread game tidak pernah kembali

#if defined(__aarch64__)
__asm__(R"(
.text
.align 4
.global mw3_fiber_tukar
.type mw3_fiber_tukar, %function
mw3_fiber_tukar:
    sub sp, sp, #160
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    stp d8, d9, [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]
    mov x9, sp
    str x9, [x0]
    mov sp, x1
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    ldp d8, d9, [sp, #96]
    ldp d10, d11, [sp, #112]
    ldp d12, d13, [sp, #128]
    ldp d14, d15, [sp, #144]
    add sp, sp, #160
    ret
.size mw3_fiber_tukar, .-mw3_fiber_tukar
.global mw3_fiber_awal
.type mw3_fiber_awal, %function
mw3_fiber_awal:
    mov x0, x19
    bl mw3_fiber_jalan
.size mw3_fiber_awal, .-mw3_fiber_awal
)");
constexpr size_t SIMPAN = 160, KE_FIBER = 0, KE_ALAMAT = 88;
#elif defined(__x86_64__)
__asm__(R"(
.text
.globl mw3_fiber_tukar
mw3_fiber_tukar:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
.globl mw3_fiber_awal
mw3_fiber_awal:
    movq %rbx, %rdi
    call mw3_fiber_jalan
)");
constexpr size_t SIMPAN = 72, KE_FIBER = 32, KE_ALAMAT = 48;   // sesudah ret tumpukan rata 16
#else
#error "arsitektur ini belum didukung"
#endif

Fiber *fiber_adopt(void) {
    g_fiberRunning = pthread_self();
#ifdef __SWITCH__
    g_fiberHandle = threadGetCurHandle();
#endif
    return static_cast<Fiber *>(calloc(1, sizeof(Fiber)));
}
Fiber *fiber_new(void (*fn)(void *), void *arg) {
    constexpr size_t TUMPUKAN = 2u << 20;
    Fiber *f = static_cast<Fiber *>(calloc(1, sizeof(Fiber)));
    uint8_t *t = static_cast<uint8_t *>(memalign(4096, TUMPUKAN));
    if (!f || !t) { free(f); free(t); return nullptr; }
    f->fn = fn;
    f->arg = arg;
    uint8_t *sp = t + TUMPUKAN - 64 - SIMPAN;
    __builtin_memset(sp, 0, SIMPAN);
    *reinterpret_cast<void **>(sp + KE_FIBER) = f;
    *reinterpret_cast<void **>(sp + KE_ALAMAT) = reinterpret_cast<void *>(mw3_fiber_awal);
    f->sp = sp;
    return f;
}
void fiber_switch(Fiber *from, Fiber *to) { mw3_fiber_tukar(&from->sp, to->sp); }
