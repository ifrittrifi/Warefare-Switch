#!/usr/bin/env python3
"""Langkah akhir WiiCompiled yang tidak dijalankan perintah translate: panggilan antarfungsi dibuat langsung.
  susun_panggilan.py <folder functions>
Tanpa ini tiap panggilan mencari alamat lewat tabel lalu menyimpan dan memulihkan 18 register pecahan.
Register yang perlu dijaga per fungsi dihitung penerjemah (fpr_mask di baris RECOMP_REGISTRATION)."""
import os, re, sys
F = sys.argv[1]
isi, mask = {}, {}
for n in sorted(os.listdir(F)):
    if n.endswith(".cpp"):
        isi[n] = open(os.path.join(F, n)).read()
        m = re.search(r"// RECOMP_REGISTRATION base 0x([0-9A-F]{8}) \w+ preserves=\w+ fpr_mask=0x([0-9A-F]{8})", isi[n])
        if not m: sys.exit(f"{n}: tidak ada RECOMP_REGISTRATION")
        mask[m[1]] = int(m[2], 16)
# r2 dan r13 (basis data kecil) diisi sekali oleh __init_registers lalu tidak pernah berubah
yml = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "mw3.yml")).read()
R13, R2 = (int(re.search(k + r":\s*0x([0-9A-Fa-f]{8})", yml)[1], 16) for k in ("sda_base", "sda2_base"))


def alamat(s):
    for r, v in ((2, R2), (13, R13)):
        lain = [x for x in re.findall(rf"^\s*(?:uint32_t )?r{r} = (.*);$", s, re.M) if x != f"ctx->gpr[{r}]"]
        if not lain: s = re.sub(rf"^(\s*(?:uint32_t )?r{r} = )ctx->gpr\[{r}\];$", rf"\g<1>0x{v:08X}u;", s, flags=re.M)
        s = s.replace(f"cached_r{r} = native_r{r};", f"cached_r{r} = 0x{v:08X}u;")
    # penulisan "pasti RAM" hanya dipercaya kalau basisnya r1: jejak tumpukan penerjemah mengabaikan urutan program,
    # sehingga register yang di tempat lain berisi 0xE0000000 (locked cache) ikut dianggap tumpukan
    s = re.sub(r"\bFlatWriteRam(\w*(?:<[^>]*>)?\((?!(?:cached_)?r1\b))", r"FlatWrite\1", s)
    s = re.sub(r"\bFlatRead((?:8|16|32|Float32|Float64)D<[^>]*>\((?:cached_)?r1\b)", r"FlatReadRam\1", s)
    return re.sub(r"ResolveStackRangeHost\((\((?!r1 |r11 )[^()]*\)), (\w+)\)", r"ResolveRangeHost(\1, 0, \2, true, true)", s)


# pembantu yang menyentuh CpuContext lewat g_currentCpuContext, bukan lewat ctx (lihat mw3_konteks di tools/patch_wc.py)
KONTEKS = re.compile(r"\b(PPC_(?:Stwcx|ReadSpr|WriteSpr|Mcrxr|Mcrfs|Mcrf|CrLogical|CrSetBit|Lswi|Lswx|Stswi|Stswx|Mffs|Mtfsb0|Mtfsb1"
                     r"|Mtfsf|Mtfsfi|Fctiw|Fcmp|PsCmpo0|PsCmpo1|PsqL|PsqSt|GetCarry|UpdateCarryAdd|UpdateCarrySub|UpdateCarryShiftRight|Divwuo))\((\s*\))?")


def konteks(s):
    hasil, ada = [], False
    for b in s.split("\n"):
        if b.startswith('extern "C"') and not b.endswith(";"): ada = "MKW_RESTRICT ctx)" in b   # versi state-free tidak punya ctx
        hasil.append(KONTEKS.sub(lambda m: f"mw3_konteks(ctx, {m[1]}" + (")" if m[2] else ", "), b) if ada else b)
    return "\n".join(hasil)


# Locked cache (0xE0000000) dipindah ke 0x8F000000, celah yang ikut dipesan di blok RAM (runtime/memory.cpp): pengulit model membaca dan
# menulisnya puluhan ribu kali per frame, dan alamat di atas 0xBFFFFFFF selalu lewat jalur lambat. Hanya kode modul; yang memakai
# "& -536870912" adalah topeng bit, bukan alamat.
def kunci(s):
    return re.subn(r"(= |\+ )-536870912(?=[;)])", rf"\g<1>{0x8F000000 - (1 << 32)}", s)


# setjmp game. longjmp-nya (runtime/hooks.inc) memulihkan register game lalu melompat ke titik host yang disimpan di sini, jadi semua
# register yang disimpan fungsi ini di variabel lokal harus dibaca ulang dari ctx.
SETJMP = "8005F5B0"
LOKAL = re.compile(r"^\s+(?:uint32_t|PPC_FPR) (r\d+|f\d+|cr|ctr|xer) = ")


def lompat(s):
    if f"func_{SETJMP}(ctx);" not in s: return s
    hasil, lokal = [], []
    for b in s.split("\n"):
        if b.startswith('extern "C"') and not b.endswith(";"): lokal = []
        m = LOKAL.match(b)
        if m and m[1] not in lokal: lokal.append(m[1])
        if b.strip() == f"func_{SETJMP}(ctx);":
            sumber = {r: f"ctx->gpr[{r[1:]}]" if r[0] == "r" else f"ctx->fpr[{r[1:]}]" if r[0] == "f" else f"ctx->{r}" for r in lokal}
            hasil += ["    if (setjmp(*mw3_titik(ctx->gpr[3])) == 0) " + b.strip(), '    __asm__ volatile("" : : "r"(ctx) : "memory");',
                      "    " + " ".join(f"{r} = {v};" for r, v in sumber.items())]
        else: hasil.append(b)
    s = "\n".join(hasil)
    if "mw3_titik" not in s: sys.exit("panggilan setjmp tidak dikenali")
    return s.replace('#include "guest_abi/guest_abi.h"\n', '#include "guest_abi/guest_abi.h"\n#include <setjmp.h>\nextern "C" jmp_buf *mw3_titik(uint32_t);\n', 1)


panggil, tetap = re.compile(r"InvokeDirectCpu<0x([0-9A-F]{8})u>\(ctx\);"), 0
pindah = 0
for n, s in isi.items():
    if "// susun_panggilan" in s: continue
    pakai, s = set(), konteks(alamat(s))
    if n[5:13] >= "8036C000":
        s, k = kunci(s)
        pindah += k
    def ganti(m):
        a = m[1]
        if a not in mask: return m[0]
        pakai.add(a)
        return f"func_{a}(ctx);" if not mask[a] else f"{{ PpcFixedNonvolatileFprGuard<0x{mask[a]:08X}u> jaga(ctx); func_{a}(ctx); }}"
    s = lompat(panggil.sub(ganti, s))
    sifat = {a for a in re.findall(r"KnownTranslatedCpuCall<0x([0-9A-F]{8})u>", s) if a in mask}
    s = re.sub(r"IsBaseTranslatedCpuTargetActive<0x[0-9A-F]{8}u>\(\)", "true", s)
    tetap += len(panggil.findall(s))
    kepala = "// susun_panggilan\n" + "".join(f"MKW_TRANSLATED_TRAIT({a}, func_{a}, 0x{mask[a]:08X}u);\n" for a in sorted(sifat)) \
        + "".join(f'extern "C" void func_{a}(CpuContext* ctx);\n' for a in sorted(pakai - sifat))
    s = s.replace('#include "guest_abi/guest_abi.h"\n', '#include "guest_abi/guest_abi.h"\n' + kepala, 1)
    if kepala not in s: sys.exit(f"{n}: header tidak ditemukan")
    open(os.path.join(F, n), "w").write(s)
# pembungkus untuk panggilan tidak langsung ke fungsi yang registernya perlu dijaga (dipakai tabel fungsi saat link)
with open(os.path.join(F, "jaga_panggilan.cpp"), "w") as f:
    f.write('#include "guest_abi/guest_abi.h"\n')
    for a, m in sorted(mask.items()):
        if m: f.write(f'extern "C" void func_{a}(CpuContext*);\nextern "C" void jaga_{a}(CpuContext* c) {{ PpcFixedNonvolatileFprGuard<0x{m:08X}u> jaga(c); func_{a}(c); }}\n')
print(f"susun_panggilan: {len(mask)} fungsi, {sum(1 for m in mask.values() if m)} dijaga, {tetap} panggilan tetap lewat tabel, {pindah} alamat locked cache dipindah")
