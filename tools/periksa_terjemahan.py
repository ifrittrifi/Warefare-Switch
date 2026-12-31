#!/usr/bin/env python3
"""Pemeriksa hasil terjemahan: semua hook utuh dan semua fungsi di peta ikut diterjemahkan.
  periksa_terjemahan.py <folder functions>"""
import os, re, sys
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
# fungsi pengulit: register pasangan tidak boleh dipotong menjadi nilai tunggal antarblok (lihat patch_wc.py)
for a in ("806A5414", "806A5B9C", "806A6400", "806A6B10"):
    n = len(re.findall(r"^\s*f(\d+)\.d = PPC_PsToScalarInline\(f\1\.d\);", open(os.path.join(sys.argv[1], f"func_{a}.cpp")).read(), re.M))
    if n: sys.exit(f"terjemahan salah: func_{a} membuang ps1 di {n} tempat (model manusia akan gepeng)")
# penerjemah melewati fungsi yang gagal dibaca tanpa menghentikan build
peta = {l.split()[0].upper(): l.split()[1] for l in open(os.path.join(akar, "mw3-map.txt")) if l.strip()}
hilang = sorted(set(peta) - ada)
print(f"fungsi di peta: {len(peta)}, diterjemahkan: {len(set(peta) & ada)}, TERLEWAT: {len(hilang)}")
for a in hilang[:200]: print("  terlewat", a, peta[a])
print(f"terjemahan: {len(kait)} hook utuh")
