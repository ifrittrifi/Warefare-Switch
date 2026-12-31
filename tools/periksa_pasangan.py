#!/usr/bin/env python3
"""Pemeriksa register pasangan (paired single) di C++ hasil terjemahan: menelusuri alur tiap fungsi dan memastikan
nilai yang disimpan sebagai pasangan tidak pernah dibaca sebagai angka tunggal, atau sebaliknya.
  periksa_pasangan.py <folder functions>      sebagai modul: periksa(teks) -> daftar (baris, pesan)"""
import os, re, sys
TULIS = re.compile(r"^\s*f(\d+)\.d = (.*);")
PASANG = re.compile(r"^\s*PpcSetPairedFprInline\(f(\d+),")
PANGGIL = re.compile(r"\bfunc_[0-9A-F]{8}(_statefree\w*)?\(|\bInvoke(Direct|Indirect)\w*(<[^>]*>)?\(")   # sebelum dan sesudah susun_panggilan.py
PAKAI = re.compile(r"(PPC_PsFromScalarInline|PPC_PsToScalarInline|PpcPsToM128Inline)\(f(\d+)\.d\)")
LABEL, GOTO = re.compile(r"^(loc_\w+):"), re.compile(r"\bgoto (loc_\w+);")

def gabung(a, b):   # keadaan per register: himpunan bit 1 = tunggal, 2 = pasangan; 0 = tidak berarti
    return tuple(x | y for x, y in zip(a, b))

def periksa(teks):
    if "PpcPsToM128Inline(f" not in teks and "PPC_PsFromScalarInline(f" not in teks: return []
    baris = teks.split("\n")
    blok, nama = {}, None
    urut = []
    for i, l in enumerate(baris):
        m = LABEL.match(l)
        if m: nama = m[1]; urut.append(nama); blok[nama] = [i, len(baris)]
        if m and len(urut) > 1: blok[urut[-2]][1] = i
    if not urut: return []
    lanjut = dict(zip(urut, urut[1:]))
    masuk = {urut[0]: (1,) * 32}
    antre, salah = [urut[0]], {}
    while antre:
        n = antre.pop(); st = list(masuk[n]); a, z = blok[n]; tumpuk = []; mati = False
        def kirim(t, s):
            if t not in blok: return
            baru = gabung(masuk[t], s) if t in masuk else tuple(s)
            if baru != masuk.get(t): masuk[t] = baru; antre.append(t)
        for i in range(a + 1, z):
            l = baris[i]
            if not mati:
                for f, r in PAKAI.findall(l):
                    s = st[int(r)]; perlu = 1 if f == "PPC_PsFromScalarInline" else 2
                    if s & (3 - perlu): salah[(i + 1, int(r))] = f"f{r} berisi {'pasangan' if perlu == 1 else 'nilai tunggal'}, dibaca {f}"
                m = TULIS.match(l)
                if m:
                    e = m[2]; c = re.fullmatch(r"f(\d+)\.d", e)
                    st[int(m[1])] = st[int(c[1])] if c else 2 if e.startswith(("PPC_PsFromScalarInline(", "PpcM128ToPsInline(")) else 1
                m = PASANG.match(l)
                if m: st[int(m[1])] = 2
                elif PANGGIL.search(l):
                    # f0-f13 tidak dipertahankan fungsi yang dipanggil (aturan PowerPC): isinya tidak berarti sampai diisi ulang
                    st[:14] = [0] * 14
                elif "PpcRestoreStackFprsInline(" in l:
                    for r in re.findall(r"\bf(\d+)\.d", l): st[int(r)] = 1
                m = GOTO.search(l)
                if m: kirim(m[1], st); mati = mati or not re.match(r"\s*if .*goto", l)
                elif re.match(r"\s*return;", l): mati = True
            k = l.strip()
            if re.match(r"(case .*|default):$", k) and tumpuk: st, mati = list(tumpuk[-1][0]), tumpuk[-1][1]
            if k.startswith("}") and tumpuk:
                s0, m0, sisa = tumpuk.pop()
                if "else" in k: tumpuk.append((s0, m0, None if mati else tuple(st))); st, mati = list(s0), m0; continue
                if sisa is not None: st = list(gabung(st, sisa)) if not mati else list(sisa); mati = False
                elif mati and tumpuk: st, mati = list(s0), m0
            if k.endswith("{"): tumpuk.append((tuple(st), mati, None))
        if not mati and n in lanjut: kirim(lanjut[n], st)
    return sorted((i, p) for (i, r), p in salah.items())

if __name__ == "__main__":
    total = 0
    for n in sorted(os.listdir(sys.argv[1])):
        if n.endswith(".cpp"):
            s = periksa(open(os.path.join(sys.argv[1], n)).read())
            if s: total += 1; print(n[5:13], len(s), "contoh baris %d: %s" % s[0])
    print(f"fungsi dengan register pasangan tertukar: {total}")
    sys.exit(1 if total else 0)
