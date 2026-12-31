#!/usr/bin/env python3
"""Tambal WiiCompiled untuk port ini: memori datar, hitungan pecahan langsung, dan penerjemah.

Pakai: patch_wc.py <dir WiiCompiled>
"""
import re
import sys
from pathlib import Path

inc = Path(sys.argv[1]) / "runtime/include/guest_abi"


def sub(path, pattern, repl, count=1):
    text = path.read_text()
    new, n = re.subn(pattern, repl, text)
    if n != count:
        sys.exit(f"patch_wc: {path.name}: '{pattern}' cocok {n} kali, harusnya {count}")
    path.write_text(new)


# Semua thread guest berbagi satu CpuContext dan hanya satu yang berjalan pada satu waktu, jadi variabel ini
# tidak perlu per-thread. Di Switch setiap akses thread_local lewat __emutls_get_address (~11% CPU).
sub(inc / "cpu_context.h", r"inline thread_local CpuContext\* g_currentCpuContext", "inline CpuContext* g_currentCpuContext")
sub(inc / "exec_guard.h", r"inline thread_local uint32_t g_currentTranslatedExecutionAddress",
    "inline uint32_t g_currentTranslatedExecutionAddress")
sub(inc / "dispatch.h", r"inline thread_local IndirectResolvedDispatchMemoEntry", "inline IndirectResolvedDispatchMemoEntry")

def isi(path, tanda, badan, ke=0):
    """Ganti badan fungsi yang diawali teks `tanda` (tepat sampai sebelum kurung kurawalnya)."""
    t = path.read_text()
    a = -1
    for _ in range(ke + 1):
        a = t.find(tanda, a + 1)
        if a < 0:
            sys.exit(f"patch_wc: {path.name}: '{tanda}' tidak ada")
    b = t.index("{", a + len(tanda))
    if t[a + len(tanda):b].strip():
        sys.exit(f"patch_wc: {path.name}: '{tanda}' bukan awal badan fungsi")
    n, z = 0, b
    while True:
        n += {"{": 1, "}": -1}.get(t[z], 0)
        z += 1
        if not n:
            break
    path.write_text(t[:b] + "{\n" + badan.strip("\n") + "\n}" + t[z:])


# ---------------- memori datar ----------------
# RAM game (0x80000000-0x93FFFFFF) diletakkan menyambung di satu blok host, jadi alamat host = dasar + alamat game.
# `dasar` ditaruh di register x28 (Switch) sehingga tidak perlu dibaca dari memori. Selain RAM ber-cache (register
# perangkat keras, FIFO GX, locked cache, alamat fisik) lewat jalur "Slow" runtime/memory.cpp seperti sebelumnya:
# satu perbandingan bertanda, tanpa membaca tabel. fungsi penjadwal (SelectThread) dikompilasi dengan MW3_LAMBAT: semua
# bacaannya lewat jalur "Slow", karena loop idle game terdeteksi di sana.
flat = inc / "flat_memory.h"
sub(flat, r"#define MKW_FLAT_GUEST_BASE .*\n", "#define MKW_FLAT_GUEST_BASE (g_mw3Dasar)\n")
sub(flat, r"(?=namespace GuestFlat \{\n)", """#if defined(__SWITCH__)
register uint8_t* g_mw3Dasar asm("x28");   // -ffixed-x28; diisi di awal tiap thread game (guest.cpp)
#else
extern uint8_t* g_mw3Dasar;
#endif
inline bool mw3_ram(uint32_t a) {
#ifdef MW3_LAMBAT
    return false;
#else
    // 0x80000000-0xBFFFFFFF saja; penunjuk rusak (misalnya 0x40000042) harus sampai ke jalur lambat, bukan menghentikan game
    return static_cast<int32_t>(a) < static_cast<int32_t>(0xC0000000u);
#endif
}

""")
sub(flat, r"#if defined\(MKW_GUEST_FLAT_FIXED_PAGE_SIZE\)\n(.*\n)#else\n(?:.*\n)*?#endif\n", lambda m: m.group(1))
sub(flat, r"#define MKW_GUEST_FLAT_FIXED_PAGE_SIZE 1\n", "")
sub(flat, r"kFlatFoldsDisplacement = false", "kFlatFoldsDisplacement = true")

pol = inc / "flat_write_policy.h"
sub(pol, r"inline constexpr bool FlatWriteSpanNeedsPolicy", "inline bool FlatWriteSpanNeedsPolicy")
isi(pol, "FlatWriteSpanNeedsPolicy(uint32_t address, uint32_t length)", "    (void)length;\n    return !mw3_ram(address);")
sub(pol, r"inline constexpr bool PsqPairWindowNeedsPolicy", "inline bool PsqPairWindowNeedsPolicy")
isi(pol, "PsqPairWindowNeedsPolicy(uint32_t base)", "    return !mw3_ram(base);")
sub(flat, r'#include "guest_abi/flat_write_policy.h"\n', "")
sub(flat, r"\Z", '\n#include "guest_abi/flat_write_policy.h"\n')

mem = inc / "memory_access.h"
sub(mem, r"kFlatMmioReadsTrap = true", "kFlatMmioReadsTrap = false")
isi(mem, "FlatWriteNeedsPolicy(uint32_t address)", "    return !mw3_ram(address);")
sub(mem, r"constexpr bool FlatDispMayWriteMmio", "bool FlatDispMayWriteMmio")
isi(mem, "FlatDispMayWriteMmio(uint32_t base)", "    return !mw3_ram(base);")
isi(mem, "bool needsRead, bool needsWrite)", """    (void)needsRead; (void)needsWrite;
    const uint32_t guestStart = base + static_cast<uint32_t>(minOffset);
    if (length == 0 || length > kPageSize || !mw3_ram(guestStart)) [[unlikely]] return nullptr;
    uint8_t* host = MKW_FLAT_GUEST_BASE + guestStart;
    __builtin_assume(host != nullptr);
    return host;""")
isi(mem, "ResolveStackRangeHost(uint32_t address, uint32_t length)", """    (void)length;
    uint8_t* host = MKW_FLAT_GUEST_BASE + address;   // tumpukan selalu di RAM
    __builtin_assume(host != nullptr);
    return host;""")


def ukuran(baca, alamat, host):
    b = [f"    if (mw3_ram({alamat[0]})) [[likely]] {{", f"        const uint8_t* p = {host};", "        T v; std::memcpy(&v, p, sizeof(T)); return MaybeByteSwap(v);", "    }"] if baca else \
        [f"    const T v = MaybeByteSwap(value); std::memcpy({host}, &v, sizeof(T));"]
    if baca:
        for n, bit in ((1, 8), (2, 16), (4, 32), (8, 64)):
            b.append(f"    if constexpr (sizeof(T) == {n}) return static_cast<T>(Read{bit}Slow({alamat[1]}));")
    return "\n".join(b)


# tulis: pemanggilnya sudah memeriksa mw3_ram (FlatWriteNeedsPolicy), atau alamatnya pasti RAM (FlatWriteRam*)
isi(mem, "T FlatLoad(uint32_t address)", ukuran(True, ("address", "address"), "MKW_FLAT_GUEST_BASE + address"))
isi(mem, "void FlatStore(uint32_t address, T value)", ukuran(False, None, "MKW_FLAT_GUEST_BASE + address"))
isi(mem, "T FlatLoadD(uint32_t base)", ukuran(True, ("base", "FlatDispAddress<D>(base)"), "FlatDispHost<D>(base)"))
isi(mem, "void FlatStoreD(uint32_t base, T value)", ukuran(False, None, "FlatDispHost<D>(base)"))
isi(mem, "FlatZero32(uint32_t address)", """    const uint32_t aligned = address & ~31u;
    if (mw3_ram(aligned)) [[likely]] { std::memset(MKW_FLAT_GUEST_BASE + aligned, 0, 32u); return; }
    WriteZero32Slow(aligned);""")
isi(mem, "bool TryReadGuestScalar(uint32_t address, T& outValue)", """    if (!mw3_ram(address)) [[unlikely]] return false;
    T value; std::memcpy(&value, MKW_FLAT_GUEST_BASE + address, sizeof(T));
    outValue = MaybeByteSwap(value);
    return true;""")
for n in ("TryWriteGuestScalarCoarse", "TryWriteGuestScalar", "TryWriteStackScalarCoarse"):
    isi(mem, f"bool {n}(uint32_t address, T value)", """    if (!mw3_ram(address)) [[unlikely]] return false;
    const T swapped = MaybeByteSwap(value);
    std::memcpy(MKW_FLAT_GUEST_BASE + address, &swapped, sizeof(T));
    return true;""")
isi(mem, "TryGetPointerCoarse(uint32_t address, uint8_t*& pointer)", """    pointer = MKW_FLAT_GUEST_BASE + address;
    return mw3_ram(address);""")
# baca lewat r1 (tumpukan, selalu di RAM): tanpa pemeriksaan. Dipasang oleh tools/susun_panggilan.py
sub(mem, r"(template <int32_t D> MKW_MEMORY_FORCE_INLINE uint8_t FlatRead8D\(uint32_t base\) \{)", lambda m: """template <typename T, int32_t D> MKW_MEMORY_FORCE_INLINE T FlatLoadRamD(uint32_t base) {
    T v; std::memcpy(&v, FlatDispHost<D>(base), sizeof(T)); return MaybeByteSwap(v);
}
template <int32_t D> MKW_MEMORY_FORCE_INLINE uint8_t FlatReadRam8D(uint32_t base) { return FlatLoadRamD<uint8_t, D>(base); }
template <int32_t D> MKW_MEMORY_FORCE_INLINE uint16_t FlatReadRam16D(uint32_t base) { return FlatLoadRamD<uint16_t, D>(base); }
template <int32_t D> MKW_MEMORY_FORCE_INLINE uint32_t FlatReadRam32D(uint32_t base) { return FlatLoadRamD<uint32_t, D>(base); }
template <int32_t D> MKW_MEMORY_FORCE_INLINE double FlatReadRamFloat32D(uint32_t base) { return PpcWidenSingleBitsInline(FlatReadRam32D<D>(base)); }
template <int32_t D> MKW_MEMORY_FORCE_INLINE double FlatReadRamFloat32D(uint32_t base, float& shadow) { return PpcWidenSingleBitsInline(FlatReadRam32D<D>(base), shadow); }
template <int32_t D> MKW_MEMORY_FORCE_INLINE double FlatReadRamFloat64D(uint32_t base) { return PpcBitCastToDoubleInline(FlatLoadRamD<uint64_t, D>(base)); }

""" + m.group(1))
psq = inc.parent / "isa/ppc_isa_quantized.h"
isi(psq, "PpcTryGetPsqReadableHostInline(uint32_t addr)", """    if (!mw3_ram(addr)) [[unlikely]] return nullptr;
    const uint8_t* host = MKW_FLAT_GUEST_BASE + addr;
    __builtin_assume(host != nullptr);
    return host;""")
isi(psq, "PpcTryGetPsqWritableHostInline(uint32_t addr)", """    if (!mw3_ram(addr)) [[unlikely]] return nullptr;
    uint8_t* host = MKW_FLAT_GUEST_BASE + addr;
    __builtin_assume(host != nullptr);
    return host;""")
isi(psq, "PpcTryGetPsqFlatHostInline(uint32_t addr)", """    if (!mw3_ram(addr)) [[unlikely]] return nullptr;
    uint8_t* host = MKW_FLAT_GUEST_BASE + addr;
    __builtin_assume(host != nullptr);
    return host;""")
isi(psq, "PpcTryGetPsqFlatWritableHostInline(uint32_t addr)", "    return PpcTryGetPsqFlatHostInline<Size>(addr);")
isi(psq, "PpcLoadPairPsqFloatDInline(uint32_t addr)", """    if (!mw3_ram(addr)) [[unlikely]] return PpcLoadPairPsqFloatFastInline(addr);
    return PpcLoadPairPsqFloatFromHostInline(MemoryInline::FlatDispHost<D>(addr - static_cast<uint32_t>(D)));""")

# ---------------- bilangan pecahan ----------------
# Bawaannya memeriksa tiap hasil (NaN, subnormal, pembulatan 25 bit) agar sama persis sampai bit terakhir dengan CPU Wii:
# 5-20 instruksi per hitungan. Di sini hitungan ARM langsung dipakai. Bedanya hanya isi NaN, bilangan di bawah 2^-126,
# dan sesekali satu bit terakhir pada fmadds yang jatuh tepat di tengah.
flo = inc.parent / "isa/ppc_isa_float.h"
isi(flo, "PpcForceSingleValueInline(double value)", "    return static_cast<float>(value);")
isi(flo, "PpcForce25BitInline(double value)", "    return value;")
isi(flo, "PpcFlushSingleForNiInline(float value)", "    return value;")
isi(flo, "PpcFpModeOperandInline(T value)", "    return value;")
isi(flo, "PpcSingleResultNeedsGenericInline(float result)", "    (void)result; return false;")
isi(flo, "PpcNeedsNiRecheckInline(float value)", "    (void)value; return false;")
isi(flo, "PpcAccurateSingleMaddIntermediateInline(double a, double c, double b)", "    return std::fma(a, c, Subtract ? -b : b);")
isi(flo, "PpcPsMaddLaneAddendInline(float b)", "    return Subtract ? -b : b;")
isi(flo, "PpcSingleValueInline(PpcLoadedSingle v)", "    return v.value;")
isi(flo, "PpcSingleBitsWidenOnHostInline(uint32_t value)", "    (void)value; return true;")
isi(flo, "PpcPairedSumInline(float a, float b)", "    return a + b;")
isi(flo, "PpcRoundedMaddInline(double a, double c, double b)", """    const float result = static_cast<float>(PpcAccurateSingleMaddIntermediateInline<Subtract, SingleMultiplier>(a, c, b));
    return Negate ? -result : result;""")
isi(flo, "PpcFnmaddInline(double a, double c, double b)", "    return -std::fma(a, c, b);")
isi(flo, "PpcFnmsubInline(double a, double c, double b)", "    return -std::fma(a, c, -b);")
isi(mem, "ConvertPpcDoubleToSingleBits(double value)", "    return PpcBitCastToU32Inline(static_cast<float>(value));")
isi(mem, "ConvertPpcKnownSingleToSingleBits(double value)", "    return PpcBitCastToU32Inline(static_cast<float>(value));")
isi(mem, "ConvertPpcShadowedSingleToSingleBits(double value, float shadow)", "    (void)value; return PpcBitCastToU32Inline(shadow);")
# jalur "Slow" tidak lagi memberi bayangan "tidak diketahui": nilainya sendiri
sub(mem, r"        shadow = kPpcUnknownSingleShadow;\n        return ReadResolvedFallbackFloat32\(a\);",
    "        const double lambat = ReadResolvedFallbackFloat32(a);\n        shadow = static_cast<float>(lambat);\n        return lambat;")
# mode NI sama di semua thread game: variabel biasa (thread_local di Switch lewat panggilan fungsi)
sub(inc.parent / "isa/ppc_isa_fpenv.h", r"inline thread_local ", "inline ", 2)
# paired single NEON: tanpa memeriksa NaN tiap hasil
sub(flo, r"    if \(PpcPairNanLaneBitsInline\(result\) != 0\) \[\[unlikely\]\]\n        return PpcResolveNanLanes3?Inline\(.*\);\n", "", 6)
sub(flo, r"    // NEON has no direct \"ordered compare\"; (?:.*\n)*?    return vbsl_f32\(ordered, negated, value\);", "    return negated;")
# muat/simpan sepasang float: balik byte di register vektor, isinya disalin apa adanya
sub(psq, r"    uint64_t raw = 0;\n    std::memcpy\(&raw, host, sizeof\(raw\)\);\n    const uint64_t swapped = __builtin_bswap64\(raw\);\n    return PpcBitCastToDoubleInline\(PpcLoadPairPsqFloatBitsPackedInline\(swapped\)\);",
    "    return vget_lane_f64(vreinterpret_f64_u8(vrev64_u8(vld1_u8(host))), 0);")
sub(psq, r"    const uint64_t quieted = PpcStorePairPsqFloatBitsPackedInline\(PpcBitCastToU64Inline\(value\)\);\n    const uint64_t swapped = __builtin_bswap64\(quieted\);\n    std::memcpy\(host, &swapped, sizeof\(swapped\)\);",
    "    vst1_u8(host, vrev64_u8(vreinterpret_u8_f64(vdup_n_f64(value))));")
# pasangan float di luar RAM (locked cache, FIFO): langsung satu akses 64 bit, tidak lewat pemilihan format
sub(psq, r"    PPC_PsqStGeneric<W, 0u>\(gqr, addr, value\);", """    if constexpr (W == 0u) MemoryInline::Write64Slow(addr, PpcBitCastToU64Inline(value));   // ps0 di separuh atas
    else PPC_PsqStGeneric<W, 0u>(gqr, addr, value);""")
# Format terkuantisasi yang dipakai pengulit model (806A6400): bobot u8/128 (GQR6) dan normal s8/64 (GQR7). Bawaannya memanggil
# pemilih format generik untuk tiap pasang nilai, ratusan ribu kali per detik.
sub(psq, r"(?=// Keep the full dispatch out of the common GQR0 float path\.\n)", r"""
template <uint32_t W, bool Tanda, uint32_t Geser>
MKW_PPC_FORCE_INLINE double mw3_muat8(uint32_t addr)
{
    using T = std::conditional_t<Tanda, int8_t, uint8_t>;
#if defined(__aarch64__)
    if (const uint8_t* host = PpcTryGetPsqReadableHostInline(addr)) [[likely]]
    {
        if constexpr (W == 0u)
        {
            uint16_t raw;
            std::memcpy(&raw, host, 2);
            const uint8x8_t b = vrev16_u8(vreinterpret_u8_u16(vdup_n_u16(raw)));   // lajur 0 = ps1, lajur 1 = ps0
            float32x2_t v;
            if constexpr (Tanda) v = vcvt_n_f32_s32(vget_low_s32(vmovl_s16(vget_low_s16(vmovl_s8(vreinterpret_s8_u8(b))))), Geser);
            else v = vcvt_n_f32_u32(vget_low_u32(vmovl_u16(vget_low_u16(vmovl_u8(b)))), Geser);
            return vget_lane_f64(vreinterpret_f64_f32(v), 0);
        }
        else return PpcMakePairedResultInline(static_cast<float>(static_cast<T>(*host)) * (1.0f / float(1u << Geser)), 1.0f).d;
    }
#endif
    if constexpr (W == 0u) return PpcLoadPairPsqIntegerFastInline<T>(addr, Geser);
    else return PpcLoadSinglePsqQuantizedFastInline<T>(addr, Geser);
}
template <uint32_t W>
MKW_PPC_FORCE_INLINE void mw3_simpan_s8_6(uint32_t addr, double value)
{
#if defined(__aarch64__)
    if (uint8_t* host = PpcTryGetPsqWritableHostInline(addr)) [[likely]]
    {
        const int32x2_t i = vcvt_n_s32_f32(vreinterpret_f32_f64(vdup_n_f64(value)), 6);   // dipotong ke nol, dijepit
        const int8x8_t b = vqmovn_s16(vcombine_s16(vqmovn_s32(vcombine_s32(i, i)), vdup_n_s16(0)));   // ps1, ps0, ...
        if constexpr (W == 0u)
        {
            const uint16_t raw = vget_lane_u16(vreinterpret_u16_s8(vrev16_s8(b)), 0);
            std::memcpy(host, &raw, 2);
        }
        else *host = static_cast<uint8_t>(vget_lane_s8(b, 1));
        return;
    }
#endif
    if constexpr (W == 0u) PpcStorePairPsqQuantizedFastInline<int8_t>(addr, value, 6u);
    else PpcStoreSinglePsqQuantizedFastInline<int8_t>(addr, value, 6u);
}

""")
MUAT8 = """    if constexpr (I >= 6u)
    {
        if (%s >> 16 == 0x0606u) return mw3_muat8<W, true, 6u>(addr);
        if (%s >> 16 == 0x0704u) return mw3_muat8<W, false, 7u>(addr);
    }
"""
SIMPAN8 = """    if constexpr (I >= 6u)
        if ((%s & 0xFFFFu) == 0x0606u) { mw3_simpan_s8_6<W>(addr, value); return; }
"""
sub(psq, r"(?=    if constexpr \(I == 0u\) return PpcPsqLGqr0Fallback<W>\(gqrValue, addr\);)", MUAT8.replace("%s", "gqrValue"))
sub(psq, r"(?=    if constexpr \(I == 0u\) PpcPsqStGqr0Fallback<W>\(gqrValue, addr, value\);)", SIMPAN8.replace("%s", "gqrValue"))
sub(psq, r"(double PPC_PsqLStateInline\(uint32_t gqr, uint32_t addr\)\n\{\n.*\n)", lambda m: m[1] + MUAT8.replace("%s", "gqr"))
sub(psq, r"(void PPC_PsqStStateInline\(uint32_t gqr, uint32_t addr, double value\)\n\{\n.*\n)", lambda m: m[1] + SIMPAN8.replace("%s", "gqr"))
# nilai subnormal disimpan apa adanya
sub(psq, r"        const uint32x2_t magnitude = vand_u32\(bits, vdup_n_u32\(0x7FFFFFFFu\)\);\n        const uint32x2_t tiny = .*\n        const uint32x2_t lanes = vbic_u32\(.*\);", "        const uint32x2_t lanes = bits;")
isi(psq, "PpcStorePsqFloatBitsInline(uint32_t value)", "    return value;")
isi(psq, "PpcLoadPsqFloatBitsInline(uint32_t value)", "    return value;")

# Katalog fungsi bawaan Mario Kart Wii (alamatnya tidak berlaku untuk game ini)
(inc / "native_cpu_calls.inc").write_text("")

# DMA locked cache: register 922 (DMAU) disimpan, menulis 923 (DMAL) menjalankan salinannya (runtime/memory.cpp)
hlp = Path(sys.argv[1]) / "runtime/src/ppc_helpers.cpp"
sub(hlp, r'(?=extern "C" void PPC_WriteSpr\()', 'extern "C" void mw3_lc_dma(uint32_t, uint32_t);\n')
sub(hlp, r"(void PPC_WriteSpr\((?:.*\n)*?)(        default:\n)",
    lambda m: m.group(1) + "        case 922: break;\n        case 923: mw3_lc_dma(g_sprShadow[922], value); break;\n" + m.group(2))

# Analisis kontrak register antarfungsi: pada fungsi yang saling memanggil hasilnya bisa berganti-ganti tanpa henti
# (terjadi pada kode Inazuma). Sesudah 64 putaran, hasil lama dan baru digabung ke arah yang lebih hati-hati
# (dibaca/mungkin ditulis = gabungan, pasti ditulis = irisan), sehingga pasti berhenti dan tetap benar.
ana = Path(sys.argv[1]) / "translator/src/Translator.Core/Analysis/GuestAbiInterproceduralAnalyzer.cs"
sub(ana, r"        while \(true\)\n        \{\n            var worklistCount = 0;", "        var putaran = 0;\n        while (true)\n        {\n            if (++putaran == 65) Console.WriteLine(\"[translator] kontrak register tidak menetap: digabung\");\n            var worklistCount = 0;")
sub(ana, r"(var next = GuestAbiContractAnalyzer\.Analyze\(Body\(ordinal\), visible\);\n)",
    lambda m: m.group(1) + "                if (putaran > 64) next = Gabung(current[ordinal], next);\n")
sub(ana, r"(?=    private static bool Equivalent\()", '''    private static GuestAbiContract Gabung(GuestAbiContract a, GuestAbiContract b) => b with
    {
        GprReadBeforeWriteMask = a.GprReadBeforeWriteMask | b.GprReadBeforeWriteMask,
        GprPossibleWriteMask = a.GprPossibleWriteMask | b.GprPossibleWriteMask,
        GprReturnMask = a.GprReturnMask | b.GprReturnMask,
        FprReadBeforeWriteMask = a.FprReadBeforeWriteMask | b.FprReadBeforeWriteMask,
        FprPossibleWriteMask = a.FprPossibleWriteMask | b.FprPossibleWriteMask,
        FprReturnMask = a.FprReturnMask | b.FprReturnMask,
        CrReadBeforeWriteMask = (byte)(a.CrReadBeforeWriteMask | b.CrReadBeforeWriteMask),
        CrPossibleWriteMask = (byte)(a.CrPossibleWriteMask | b.CrPossibleWriteMask),
        ReadsXerBeforeWrite = a.ReadsXerBeforeWrite || b.ReadsXerBeforeWrite,
        MayWriteXer = a.MayWriteXer || b.MayWriteXer,
        ReadsCtrBeforeWrite = a.ReadsCtrBeforeWrite || b.ReadsCtrBeforeWrite,
        MayWriteCtr = a.MayWriteCtr || b.MayWriteCtr,
        ReadsLrBeforeWrite = a.ReadsLrBeforeWrite || b.ReadsLrBeforeWrite,
        MayWriteLr = a.MayWriteLr || b.MayWriteLr,
        ReadsFpscrBeforeWrite = a.ReadsFpscrBeforeWrite || b.ReadsFpscrBeforeWrite,
        MayWriteFpscr = a.MayWriteFpscr || b.MayWriteFpscr,
        GqrReadBeforeWriteMask = (byte)(a.GqrReadBeforeWriteMask | b.GqrReadBeforeWriteMask),
        GqrPossibleWriteMask = (byte)(a.GqrPossibleWriteMask | b.GqrPossibleWriteMask),
        HidReadBeforeWriteMask = (byte)(a.HidReadBeforeWriteMask | b.HidReadBeforeWriteMask),
        HidPossibleWriteMask = (byte)(a.HidPossibleWriteMask | b.HidPossibleWriteMask),
        GprDefiniteWriteMask = a.GprDefiniteWriteMask & b.GprDefiniteWriteMask,
        FprDefiniteWriteMask = a.FprDefiniteWriteMask & b.FprDefiniteWriteMask,
        CrDefiniteWriteMask = (byte)(a.CrDefiniteWriteMask & b.CrDefiniteWriteMask),
        DefinitelyWritesXer = a.DefinitelyWritesXer && b.DefinitelyWritesXer,
        DefinitelyWritesCtr = a.DefinitelyWritesCtr && b.DefinitelyWritesCtr,
        DefinitelyWritesLr = a.DefinitelyWritesLr && b.DefinitelyWritesLr,
        DefinitelyWritesFpscr = a.DefinitelyWritesFpscr && b.DefinitelyWritesFpscr,
        GqrDefiniteWriteMask = (byte)(a.GqrDefiniteWriteMask & b.GqrDefiniteWriteMask),
        HidDefiniteWriteMask = (byte)(a.HidDefiniteWriteMask & b.HidDefiniteWriteMask),
        BoundaryFlags = a.BoundaryFlags | b.BoundaryFlags
    };

''')
# Tabel lompatan (switch): di fungsi panjang alamat tabelnya dimuat ke register tetap (r14-r31) jauh sebelum dipakai,
# melewati batas pencarian 192 instruksi (make_user_button, gpiProcessSearch). Sesudah batas itu pencarian diteruskan
# selama register tersebut tidak diisi hal lain, sehingga nilainya tetap pasti.
jt = Path(sys.argv[1]) / "translator/src/Translator.Core/Disassembly/JumpTableDetector.cs"
sub(jt, r"(TryResolveLisAddiConstant\(IReadOnlyList(?:.*\n)*?        for \(var i = startIndex - 1; i >= 0) && startIndex - i <= MaxBacktrackInstructions; i--\)",
    lambda m: m.group(1) + "; i--)")
sub(jt, r"(                value = unchecked\(\(uint\)\(hi \+ low\)\);\n                return true;\n            \}\n)",
    lambda m: m.group(1) + """
            if (startIndex - i > MaxBacktrackInstructions && DefinesGpr(ins, dest.Number))
            {
                break;
            }
""")
# Register pasangan (paired single) di pertemuan antarblok. Bawaannya register dianggap berisi pasangan hanya bila SEMUA jalur
# masuk mengisinya dengan pasangan; bila tidak, separuh nilainya (ps1) dibuang di jalur yang berisi pasangan. Fungsi pengulit
# game (806A5414, 806A5B9C, 806A6400, 806A6B10) memuat matriks tulang di satu putaran dan memakainya di putaran berikutnya:
# ps1 hilang, Y semua vertex menjadi sama dengan X, sehingga manusia dan tangan pemain gepeng dan tidak terlihat.
# Sekarang cukup SATU jalur berisi pasangan (termasuk jalur blok ke dirinya sendiri); nilai tunggal dari jalur lain digandakan
# (ps1 = ps0), sama seperti isi register sesudah lfs di CPU aslinya.
loc = Path(sys.argv[1]) / "translator/src/Translator.Core/CodeGen/CxxLinearCodeGenerator.Locals.cs"
sub(loc, r"(inMasks|outMasks)\[i\] = isEntryBlock\[i\] \? 0u : allFloatRegisters;", lambda m: m.group(1) + "[i] = 0u;", 2)
sub(loc, r"        const uint allFloatRegisters = uint\.MaxValue;\n", "")
sub(loc, r"            var label = blocks\[i\]\.Label;\n            predecessors\[i\] = cfg\.Predecessors\(label\)\n                \.Where\(p => !p\.Equals\(label, StringComparison\.OrdinalIgnoreCase\)\)\n                \.ToList\(\);",
    "            predecessors[i] = cfg.Predecessors(blocks[i].Label).ToList();")
sub(loc, r"newIn &= outMasks\[blockIndices\[preds\[p\]\]\];", "newIn |= outMasks[blockIndices[preds[p]]];")
# Phi di awal blok tidak ditulis ke C++ (register tetap f0..f31), jadi tidak mengubah isi register: keadaannya sudah ditentukan
# gabungan jalur masuk di atas. Bawaannya phi menghapus tanda pasangan bila satu saja jalurnya tunggal, sehingga keadaan keluar
# blok berbunyi "tunggal" padahal isinya pasangan, dan blok berikutnya membaca bit pasangan sebagai satu angka (manusia hilang).
sub(loc, r"(var destBit = PairedFloatRegisterBit\(phi\.Destination\);\n\s*if \(destBit < 0)\)",
    lambda m: m.group(1) + " || Translator.Core.Analysis.GuestStateLivenessAnalyzer.IsCoalescedPhi(phi))")
# Bentuk bertitik (Rc=1) ps_add. ps_sub. ps_mul. ps_merge10. dst. belum dikenal penerjemah (dipakai port Wii lain,
# mis. 0x800A8740). Diperlakukan seperti bentuk bertitik yang sudah dikenal (ps_muls0. dst.): hasilnya sama dengan
# bentuk tanpa titik; CR1 (tanda pengecualian FPSCR) tidak diisi.
lps = Path(sys.argv[1]) / "translator/src/Translator.Core/Lifting/PpcLifter.PairedSingle.cs"
sub(lps, r"(string Reg\(int idx\) => RegisterOperandName\(ops, idx\);\n)",
    lambda m: m.group(1) + "        if (mnemonic.StartsWith(\"ps_\", StringComparison.Ordinal)) mnemonic = mnemonic.TrimEnd('.');\n")
# Fungsi yang di-hook (runtime/hooks.inc) diganti saat link lewat --wrap, jadi panggilannya harus tetap panggilan sungguhan.
# Tanpa ini penerjemah menyalin isi fungsi pendek ke pemanggilnya: GXReadDrawSync membaca register GPU yang tidak ada
# (game menunggu token selamanya, layar hitam) dan OSRestoreInterrupts tidak pernah menyela thread yang berputar.
src = Path(sys.argv[1]) / "translator/src"
kait = sorted(set(re.findall(r"(?:^(?:TRACE|SKIP)\(|__wrap_func_)([0-9A-F]{8})",
                             "\n".join(f.read_text() for f in sorted((Path(__file__).resolve().parent.parent / "runtime").glob("*.inc"))), re.M)))
if (Path(__file__).resolve().parent.parent / "runtime/hooks.inc").exists() and len(kait) < 30:   # sebelum ada runtime: tanpa hook
    sys.exit(f"patch_wc: hanya {len(kait)} hook terbaca dari hooks.inc")
(src / "Translator.Core/Analysis/Kait.cs").write_text(
    "using System.Collections.Generic;\n\nnamespace Translator.Core.Analysis;\n\n"
    "public static class Kait\n{\n    public static readonly IReadOnlySet<uint> Alamat = new HashSet<uint>\n    {\n        "
    + ", ".join(f"0x{a}u" for a in kait) + "\n    };\n}\n")
cli = src / "Translator.Cli/Program.cs"
sub(cli, r"(    blocked\.UnionWith\(modPatchedAddresses\);\n)", lambda m: m.group(1) + "    blocked.UnionWith(Kait.Alamat);\n")
sub(cli, r"(eligible = component\.All\(address =>\n)", lambda m: m.group(1) + "                        !Kait.Alamat.Contains(address) &&\n")
sub(cli, r"(!stateFreeAbiFunctions\.Contains\(address\) && )(?=!modOverridableCallTargets)", lambda m: m.group(1) + "!Kait.Alamat.Contains(address) && ")
sub(cli, r"(callContractsByIndex\[i\] = residentTranslationExclusions\.Contains\(address\) \|\|\n)",
    lambda m: m.group(1) + "                                          Kait.Alamat.Contains(address) ||\n")
# Tabel lompatan besar: menu dan pertempuran memakai switch dengan 2.021 cabang (801084BC), di atas batas 512 bawaan,
# sehingga cabangnya tidak ikut diterjemahkan dan game berhenti di sana ("target lompatan tidak ada").
sub(jt, r"upperBound < 0 \|\|\n(\s*)upperBound >= MaxEntryCount\)", lambda m: "upperBound < 0 ||\n" + m.group(1) + "upperBound >= 8192)")
# Kode yang dimuat saat jalan (program di bank suara EA): tujuan yang bukan fungsi terjemahan dicoba lewat penafsir
# (runtime/tafsir.inc) sebelum dilaporkan sebagai kesalahan.
dsp = Path(sys.argv[1]) / "runtime/include/guest_abi/dispatch.h"
sub(dsp, r"(?=MKW_PPC_NO_INLINE inline void InvokeIndirectJumpSlow)", 'extern "C" bool mw3_tafsir(uint32_t, CpuContext*);\n')
sub(dsp, r"\n    ReportMissingIndirectJumpTarget\(target, cpu\);\n\}", "\n    if (mw3_tafsir(target, cpu)) return;\n    ReportMissingIndirectJumpTarget(target, cpu);\n}")
sub(dsp, r"\n        return;\n    \}\n    ReportMissingCpuTarget\(target, cpu\);\n\}(?=\n\ninline void InvokeIndirectCpu\()", "\n        return;\n    }\n    if (mw3_tafsir(target, cpu)) return;\n    ReportMissingCpuTarget(target, cpu);\n}")
# ---------------- FIFO grafis ----------------
# Game menulis +-600 ribu kali per frame ke 0xCC008000 saat balapan. Bawaannya tiap tulisan melewati ColdWrite (menyimpan
# semua register), FlatWrite*, Write*Slow, lalu wr(). Di sini nilainya langsung disalin ke penampung FIFO (host.h, gx.cpp):
# di tempat bila alamatnya diketahui saat kompilasi, atau di awal ColdWrite bila tidak.
sub(mem, r'extern "C" \{\n(?=[^}]*GX_HLE_FIFO_WriteBurst)', '''extern uint8_t g_gxTampung[];
extern uint32_t g_gxIsi;
extern "C" void gx_write(const uint8_t*, uint32_t);
__attribute__((always_inline)) inline void mw3_fifo(const void* data, uint32_t n) {
    const uint32_t i = g_gxIsi;
    if (__builtin_expect(i + n < (32u << 10), 1)) { __builtin_memcpy(g_gxTampung + i, data, n); g_gxIsi = i + n; }
    else gx_write(static_cast<const uint8_t*>(data), n);
}
#define MW3_FIFO 0xCC008000u
extern "C" {
''')
sub(mem, r"    void GX_HLE_FIFO_WriteFloat\(float val\);\n(?:.*\n){5}(?=\})", """#define MW3_SISIP __attribute__((always_inline)) inline void
    MW3_SISIP GX_HLE_FIFO_Write8(uint8_t v) { mw3_fifo(&v, 1); }
    MW3_SISIP GX_HLE_FIFO_Write16(uint16_t v) { v = __builtin_bswap16(v); mw3_fifo(&v, 2); }
    MW3_SISIP GX_HLE_FIFO_Write32(uint32_t v) { v = __builtin_bswap32(v); mw3_fifo(&v, 4); }
    MW3_SISIP GX_HLE_FIFO_WriteFloat(float f) { uint32_t v; __builtin_memcpy(&v, &f, 4); GX_HLE_FIFO_Write32(v); }
    MW3_SISIP GX_HLE_FIFO_WriteCommand(uint8_t c, uint32_t a, uint32_t b) {
        uint8_t d[9]; d[0] = c; a = __builtin_bswap32(a); b = __builtin_bswap32(b);
        __builtin_memcpy(d + 1, &a, 4); __builtin_memcpy(d + 5, &b, 4); mw3_fifo(d, 9);
    }
    MW3_SISIP GX_HLE_FIFO_WriteBurst(const uint8_t* data, uint32_t sizeBytes) { mw3_fifo(data, sizeBytes); }
""")
sub(mem, r"(MKW_PPC_COLD_PRESERVE inline void ColdWrite\(uint32_t address, Args\.\.\. args\) \{\n)    Write\(address, args\.\.\.\);\n\}", lambda m: m.group(1) + """    if constexpr (sizeof...(Args) == 1 && (std::is_integral_v<Args> && ...)) {
        if (address == MW3_FIFO) { const auto be = MaybeByteSwap(args...); mw3_fifo(&be, sizeof be); return; }
    }
    Write(address, args...);
}
template <auto Write, typename Nilai, typename... Args>    // stfs: satu kata 32 bit
MKW_PPC_COLD_PRESERVE inline void ColdWriteF32(uint32_t address, Nilai value, Args... args) {
    if (address == MW3_FIFO) {
        uint32_t be;
        if constexpr (sizeof(Nilai) == 4) std::memcpy(&be, &value, 4); else be = ConvertPpcDoubleToSingleBits(value);
        be = MaybeByteSwap(be); mw3_fifo(&be, 4); return;
    }
    Write(address, value, args...);
}""")
t = mem.read_text()
t = re.sub(r"ColdWrite<(\w*Float32\w*)>", r"ColdWriteF32<\1>", t)
n = 0
for nama, tipe, bit in (("8", "uint8_t value", "value"), ("16", "uint16_t value", "value"), ("32", "uint32_t value", "value"),
                        ("Float32", "double value", "ConvertPpcDoubleToSingleBits(value)"), ("Float32Native", "float value", "PpcBitCastToU32Inline(value)"),
                        ("Float32KnownSingle", "double value", "ConvertPpcKnownSingleToSingleBits(value)"),
                        ("Float32Shadow", "double value, float shadow", "ConvertPpcShadowedSingleToSingleBits(value, shadow)")):
    for akhir, arg, alamat in (("", "address", "address"), ("D", "base", "FlatDispAddress<D>(base)")):
        kepala = f"void FlatWrite{nama}{akhir}(uint32_t {arg}, {tipe}) {{\n"
        if t.count(kepala) != 1:
            sys.exit(f"patch_wc: FlatWrite{nama}{akhir} tidak ditemukan")
        t = t.replace(kepala, kepala + f"    if (__builtin_constant_p({alamat}) && {alamat} == MW3_FIFO) {{ const auto be = MaybeByteSwap({bit}); mw3_fifo(&be, sizeof be); return; }}\n")
mem.write_text(t)

# ---------------- modul REL ----------------
# Bawaannya BSS modul ditaruh sesudah berkas (cara Mario Kart Wii). Pemuat MW3 memakai OSLinkFixed: BSS mulai di fixSize,
# menimpa tabel relokasi. Tanpa ini semua alamat variabel game salah.
relcs = Path(sys.argv[1]) / "translator/src/Translator.Core/Parsing/Rel/RelFile.cs"
sub(relcs, r"var bssOffset = AlignUp\(CalculateBssOffset\(raw\.Length\), bssAlign\);\n(\s*)var totalSize = checked\(bssOffset \+ bssSize\);",
    lambda m: "var fixSize = ReadUInt32(raw, 0x48);\n" + m.group(1) + "var bssOffset = AlignUp(fixSize, bssAlign);\n" + m.group(1)
    + "var totalSize = Math.Max((uint)raw.Length, checked(bssOffset + bssSize));")
sub(relcs, r"(            ApplyRelocations\(buffer, baseAddress, dolBaseAddress\);\n        \}\n)",
    lambda m: m.group(1) + "        Array.Clear(buffer, (int)ReadUInt32(_raw, 0x48), buffer.Length - (int)ReadUInt32(_raw, 0x48));\n")
# ---------------- pengecualian state-free ----------------
# Penerjemah berhenti ("State-free ABI at X retained CpuContext access") bila fungsi yang dipilihnya untuk panggilan tanpa
# CpuContext ternyata masih membutuhkannya. Fungsi di berkas MW3_TANPA_STATEFREE dikeluarkan dari pilihan itu (pemanggilnya
# ikut keluar sendiri) dan memakai panggilan biasa: hasilnya sama, hanya sedikit lebih lambat. Lihat tools/terjemahkan.sh.
sub(cli, r"(            var eligibleComponents = components\n)", lambda m: '''            var tanpaStateFree = new HashSet<uint>();
            if (Environment.GetEnvironmentVariable("MW3_TANPA_STATEFREE") is { Length: > 0 } berkasTanpa && System.IO.File.Exists(berkasTanpa))
                foreach (var baris in System.IO.File.ReadAllLines(berkasTanpa))
                    if (baris.Trim() is { Length: 8 } teks) tanpaStateFree.Add(Convert.ToUInt32(teks, 16));
''' + m.group(1))
sub(cli, r"(eligible = component\.All\(address =>\n)", lambda m: m.group(1) + "                        !tanpaStateFree.Contains(address) &&\n")
print("patch_wc: ok")

# Fungsi terjemahan menerima ctx sebagai __restrict: kompiler boleh menganggap tidak ada yang mengubahnya lewat jalan lain. Beberapa
# pembantu justru membaca dan menulis konteks lewat g_currentCpuContext, jadi hasilnya (misalnya CR0 dari stwcx.) terbuang dan
# penguncian game dikira gagal selamanya. susun_panggilan.py mengalihkan panggilannya ke sini.
abi = inc / "guest_abi.h"
abi.write_text(abi.read_text() + """
template <class F, class... A>
__attribute__((always_inline)) inline auto mw3_konteks(CpuContext *ctx, F f, A... a) {
    __asm__ volatile("" : : "r"(ctx) : "memory");
    if constexpr (std::is_void_v<decltype(f(a...))>) {
        f(a...);
        __asm__ volatile("" : : "r"(ctx) : "memory");
    } else {
        auto r = f(a...);
        __asm__ volatile("" : : "r"(ctx) : "memory");
        return r;
    }
}
""")
