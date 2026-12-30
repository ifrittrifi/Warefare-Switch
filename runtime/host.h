// Antarmuka C antara kode guest (clang) dan sisi Switch (devkitA64 GCC).
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void host_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* Menghentikan thread guest setelah kesalahan fatal; tidak pernah kembali. */
void host_guest_halt(void) __attribute__((noreturn));
const uint8_t *guest_ptr(uint32_t addr, uint32_t len);   /* NULL bila di luar RAM */
int guest_load_dol(const char *path);
int guest_load_fst(const char *fstPath, const char *gameDir);   /* sesudah load_dol */
void guest_run(void);
void guest_idle_tick(void);                               /* retrace saat penjadwal menganggur */
void guest_jejak(void);
void guest_status(void);                                  /* tulis posisi terakhir ke log */

/* pengukur waktu (mikrodetik, akumulasi): siapkan vertex/tekstur, rekam perintah GPU, baca disc, menunggu retrace */
extern uint32_t g_gpuPuncak;                   // waktu GPU terlama satu frame sejak laporan terakhir, mikrodetik (gpu.cpp)
enum { PERF_DRAW, PERF_SHOW, PERF_DISC, PERF_WAIT, PERF_AUDIO, PERF_GXWAIT, PERF_GPU, PERF_N };
extern uint64_t g_perf[PERF_N];
uint64_t host_us(void);

/* keluaran suara: stereo 16-bit 32 kHz */
void host_audio(const int16_t *lr, int frames);
int host_audio_level(void);   /* sampel yang masih mengantre untuk diputar */

/* keadaan gamepad sebagai tombol/stik Classic Controller (stik -1..1, atas positif) */
typedef struct { uint32_t buttons; float lx, ly, rx, ry; } HostPad;
void host_pad_get(HostPad *out);


void gx_write(const uint8_t *data, uint32_t len);         /* byte FIFO, urutan big-endian */
/* pengurai berjalan di inti CPU sendiri: gx_flush menyerahkan sisa byte, gx_tunggu menunggu GPU tiruan */
void gx_flush(void);
uint64_t gx_kirim(void);
int gx_tunggu(uint64_t nomor, uint32_t us);   /* GXDrawDone: 1 bila pengurai sudah selesai */
void gx_rekam_mulai(void);                                /* GXBeginDisplayList .. GXEndDisplayList */
uint32_t gx_rekam_selesai(uint32_t ke, uint32_t muat);
/* byte FIFO yang sudah ditulis game dan yang sudah diurai: dipakai meniru penunjuk FIFO (memory.cpp) */
uint64_t gx_byte_tulis(void);
uint64_t gx_byte_urai(void);
/* token GPU (BP 0x47/0x48) yang sudah dilewati pengurai (gxsync.inc) */
uint32_t gx_token(void);
int gx_token_ambil(uint32_t *nilai);                      /* token berinterupsi berikutnya, 0 = tidak ada */
int gx_token_menunggu(void);                              /* masih ada data FIFO yang belum diurai */
/* nomor urut pada aliran FIFO */
uint32_t gx_nomor_baru(void);
uint32_t gx_nomor_kini(void);
int gx_nomor_selesai(uint32_t nomor);                     /* pengurai sudah melewati nomor itu */
typedef struct {
    uint64_t bytes, draws, vertices, xf_loads, bp_loads, cp_loads, display_lists, frames, errors;
    uint32_t clear_rgba;                                  /* 0xRRGGBBAA dari BP 0x4F/0x50 */
} GxStats;
void gx_get_stats(GxStats *out);
void gx_reset(void);
uint64_t gx_tunggu_layar(void);                           /* mikrodetik pengurai menunggu GPU/layar */
/* ukuran EFB; frame diambil lewat gx_take_frame (gx_frame.h) */
#define GX_WIDTH 640
#define GX_HEIGHT 528
#ifdef __cplusplus
}
#endif
#ifdef __cplusplus
// Penampung FIFO milik gx.cpp. Kode game menulis 1-4 byte jutaan kali per detik, jadi jalur biasanya disalin ke pemanggil.
constexpr uint32_t GX_TAMPUNG = 32u << 10;
extern uint8_t g_gxTampung[GX_TAMPUNG];
extern uint32_t g_gxIsi;
template <class T> inline void gx_tulis(T v) {   // v sudah big endian
    const uint32_t i = g_gxIsi;
    if (__builtin_expect(i + sizeof(T) < GX_TAMPUNG, 1)) { __builtin_memcpy(g_gxTampung + i, &v, sizeof(T)); g_gxIsi = i + sizeof(T); }
    else gx_write(reinterpret_cast<const uint8_t *>(&v), sizeof(T));
}
#endif
