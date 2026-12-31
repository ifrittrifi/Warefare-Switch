#!/usr/bin/env python3
"""Pemeriksa hasil terjemahan: semua hook utuh dan semua fungsi di peta ikut diterjemahkan.
  periksa_terjemahan.py <folder functions>"""
import os, re, sys
sys.stdout.reconfigure(line_buffering=True)
from collections import Counter
akar = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
kait = set()
for hook in (os.path.join(akar, "runtime", n) for n in ("curang.inc", "hooks.inc")):
    if os.path.exists(hook): kait |= set(re.findall(r"(?:^(?:TRACE|SKIP)\(|__wrap_func_)([0-9A-F]{8})", open(hook).read(), re.M))
salah, ada = Counter(), set()
for nama in os.listdir(sys.argv[1]):
    if not nama.endswith(".cpp"): continue
    ada.add(nama[5:13])
    isi = open(os.path.join(sys.argv[1], nama)).read()
    salah.update(a for a in re.findall(r"// inline leaf 0x([0-9A-F]{8})|func_([0-9A-F]{8})_statefree", isi) for a in a if a in kait)
if not ada: sys.exit("tidak ada fungsi hasil terjemahan")
for a in sorted(kait - ada): salah[a + " (tidak diterjemahkan)"] += 1
for a, n in sorted(salah.items()): print(f"hook {a} terlewati di {n} tempat")
if salah: sys.exit("terjemahan salah: hook di atas tidak akan bekerja")
# register pasangan: nilainya tidak boleh tertukar dengan angka tunggal, dan fungsi pengulit tidak boleh membuang ps1 (lihat patch_wc.py)
from periksa_pasangan import periksa
KULIT, tertukar = ("806A5414", "806A5B9C", "806A6400", "806A6B10"), []
rusak = []
for a in sorted(ada):
    isi = open(os.path.join(sys.argv[1], f"func_{a}.cpp")).read()
    masalah = periksa(isi)
    if masalah: tertukar.append(a)
    # matriks tulang tinggal di f14-f31 sepanjang putaran; f0-f13 hanya dicatat
    if a in KULIT and any(int(p.split()[0][1:]) >= 14 for _, p in masalah): rusak.append(a)
    for b, p in masalah[:20 if a in KULIT else 1]:
        print(f"  pasangan tertukar: func_{a} baris {b}: {p}\n      " + isi.split("\n")[b - 1].strip()[:150])
    if a in KULIT:
        n = len(re.findall(r"^\s*f(\d+)\.d = PPC_PsToScalarInline\(f\1\.d\);", isi, re.M))
        if n: sys.exit(f"terjemahan salah: func_{a} membuang ps1 di {n} tempat (model manusia akan gepeng)")
print(f"register pasangan: {len(ada)} fungsi diperiksa, {len(tertukar)} tertukar")
if rusak: sys.exit("terjemahan salah: fungsi pengulit membaca register pasangan yang tertukar (model manusia akan hilang)")
# penerjemah melewati fungsi yang gagal dibaca tanpa menghentikan build
peta = {l.split()[0].upper(): l.split()[1] for l in open(os.path.join(akar, "mw3-map.txt")) if l.strip()}
hilang = sorted(set(peta) - ada)
print(f"fungsi di peta: {len(peta)}, diterjemahkan: {len(set(peta) & ada)}, TERLEWAT: {len(hilang)}")
for a in hilang[:200]: print("  terlewat", a, peta[a])
print(f"terjemahan: {len(kait)} hook utuh")
