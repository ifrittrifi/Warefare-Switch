#!/usr/bin/env python3
"""Cari fungsi dan variabel SDK Wii di main.dol dengan mencocokkan kodenya ke game acuan yang punya tabel simbol.

  cari_simbol.py <acuan.dol> <acuan.elf> <main.dol> <simbol.txt> [NAMA_ATAU_ALAMAT_ACUAN ...]

Acuan: game/sys/main.dol dan game/files/InazumaWii.elf di repo Inazuma-Switch.
Hasil per baris: alamat  jenis  skor  nama. jenis: F = fungsi, V = variabel. skor 1.000 = kode sama persis
(selain alamat). '?' = kurang dari 0.90 atau ada calon lain yang sama kuat: harus diperiksa di disassembly.
"""
import struct, sys, difflib
from collections import defaultdict, Counter

u32 = lambda b, o: struct.unpack_from(">I", b, o)[0]
BATAS = 0x80286000          # acuan: sesudah ini SDK dan pustaka


def segmen(d):
    return [(u32(d, i*4), u32(d, 0x48+i*4), u32(d, 0x90+i*4), i < 7) for i in range(18) if u32(d, 0x90+i*4)]


class Kode:
    def __init__(self, d):
        self.w = {}
        self.rentang = []
        for o, a, z, teks in segmen(d):
            if teks:
                n = z // 4
                self.rentang.append((a, a + n*4))
                self.w.update(zip(range(a, a + n*4, 4), struct.unpack_from(">%dI" % n, d, o)))
        self.r13, self.r2 = self.basis(d)

    def basis(self, d):
        """r13 dan r2 dari pasangan lis/ori di __init_registers."""
        hasil, tinggi = {}, {}
        a = u32(d, 0xE0)
        for a in sorted(x for x in self.w if x < self.rentang[0][1]):
            x = self.w[a]; op, rd, ra, imm = x >> 26, x >> 21 & 31, x >> 16 & 31, x & 0xFFFF
            if op == 15 and ra == 0 and rd in (2, 13): tinggi[rd] = imm << 16
            elif op == 24 and ra in (2, 13) and ra in tinggi and rd == ra: hasil.setdefault(ra, tinggi[ra] | imm)
            elif op == 14 and rd in (2, 13) and ra == rd and ra in tinggi: hasil.setdefault(ra, tinggi[ra] + (imm ^ 0x8000) - 0x8000)
        return hasil.get(13, 0), hasil.get(2, 0)


def topeng(x):
    a = x >> 26
    if a in (16, 18): return x & 0xFC000003
    if a == 15: return x & 0xFFFF0000 if x >> 16 & 31 else x & 0xFFE00000
    if a in (14, 24) or 32 <= a < 56: return x & 0xFFFF0000
    if a in (56, 57, 60, 61): return x & 0xFFFFF000
    return x


def tuju(x, a):
    if x >> 26 != 18: return None
    t = x & 0x3FFFFFC
    return (a + t - ((t & 0x2000000) << 1)) & 0xFFFFFFFF


def simbol_elf(e):
    shoff, n = u32(e, 32), struct.unpack_from(">H", e, 48)[0]
    sh = [struct.unpack_from(">10I", e, shoff + i*40) for i in range(n)]
    tab = next(s for s in sh if s[1] == 2); stro = sh[tab[6]][4]
    f, v = {}, {}
    for o in range(tab[4], tab[4] + tab[5], 16):
        nm, a, z, info = struct.unpack_from(">IIIB", e, o)
        nama = e[stro+nm:e.index(b"\0", stro+nm)].decode("latin1")
        if info & 15 == 2 and z >= 4: f[a] = (z, nama)
        elif info & 15 == 1 and nama: v[a] = (z, nama)
    return f, v


def alamat_data(k, awal, n):
    """{indeks instruksi: alamat} yang dirujuk lewat r13/r2 atau pasangan lis + D-form."""
    tinggi, hasil = {}, {}
    for i in range(n):
        x = k.w.get(awal + i*4)
        if x is None: break
        op, rd, ra, imm = x >> 26, x >> 21 & 31, x >> 16 & 31, x & 0xFFFF
        s = (imm ^ 0x8000) - 0x8000
        dform = op == 14 or 32 <= op < 56
        if op == 15 and ra == 0: tinggi[rd] = imm << 16; continue
        if dform and ra == 13: hasil[i] = k.r13 + s
        elif dform and ra == 2: hasil[i] = k.r2 + s
        elif dform and ra in tinggi: hasil[i] = (tinggi[ra] + s) & 0xFFFFFFFF
        elif op == 24 and rd in tinggi: hasil[i] = tinggi[rd] | imm
        if op in (14, 24) or 32 <= op < 36 or 40 <= op < 44: tinggi.pop(ra if op == 24 else rd, None)
    return hasil


def main(p_acuan, p_elf, p_target, p_out, *cari):
    d1, d2 = open(p_acuan, "rb").read(), open(p_target, "rb").read()
    A, B = Kode(d1), Kode(d2)
    fung, var = simbol_elf(open(p_elf, "rb").read())
    print(f"r13={B.r13:08X} r2={B.r2:08X} entri={u32(d2, 0xE0):08X} bss={u32(d2, 0xD8):08X}+{u32(d2, 0xDC):X}")
    tb = {a: topeng(x) for a, x in B.w.items()}
    awal_b = {t for a, x in B.w.items() if x & 1 for t in [tuju(x, a)] if t in B.w}
    awal_b |= {a for a in B.w if B.w.get(a-4) in (0x4E800020, 0) and B.w[a] >> 16 == 0x9421}
    N = 4
    idx = defaultdict(list)
    for a in B.w:
        g = tuple(tb.get(a + i*4) for i in range(N))
        if None not in g: idx[g].append(a)

    def seq(k, a, n): return [topeng(k.w.get(a + i*4, 0)) for i in range(n)]
    def skor(s1, b):
        s2 = seq(B, b, len(s1))
        if s1 == s2: return 1.0
        return min(0.999, difflib.SequenceMatcher(None, s1, s2, autojunk=False).ratio())

    cocok = {}                              # acuan -> (target, skor, tunggal)
    for a, (z, nama) in fung.items():
        if a < BATAS or a not in A.w or z < 16: continue
        n = z // 4
        s1 = seq(A, a, n)
        suara = Counter()
        for i in range(max(1, n - N + 1)):
            pos = idx.get(tuple(s1[i:i+N]), ())
            if len(pos) <= 40:
                for p in pos: suara[p - i*4] += 1
        calon = {}
        for p, _ in suara.most_common(12):
            for d in range(0, 0x44, 4):     # versi SDK lain menggeser isi fungsi beberapa instruksi
                for q in {p - d, p + d}:
                    if q in awal_b: calon[q] = 1
        if not calon: continue
        nilai = sorted(((skor(s1[:400], q), q) for q in calon), reverse=True)
        if nilai[0][0] >= 0.6:
            cocok[a] = (nilai[0][1], nilai[0][0], len(nilai) < 2 or nilai[0][0] - nilai[1][0] > 0.02)

    # Panggilan di posisi yang sama pada pasangan yang cocok menunjuk fungsi yang sama; juga untuk data.
    def sejajar(a, b, n):
        s1, s2 = seq(A, a, n), seq(B, b, n)
        if s1 == s2: return [(i, i) for i in range(n)]
        m = difflib.SequenceMatcher(None, s1, s2, autojunk=False).get_matching_blocks()
        return [(x.a + i, x.b + i) for x in m if x.size >= 3 for i in range(x.size)]
    for _ in range(4):
        pilih = defaultdict(Counter)
        for a, (b, s, satu) in cocok.items():
            if s < 0.85 or not satu: continue
            for i, j in sejajar(a, b, min(400, fung[a][0] // 4)):
                x, y = A.w.get(a + i*4, 0), B.w.get(b + j*4, 0)
                t, r = tuju(x, a + i*4), tuju(y, b + j*4)
                if t in fung and r in B.w and x & 1 and y & 1: pilih[t][r] += 1
        ganti = 0
        for t, c in pilih.items():
            r, n = c.most_common(1)[0]
            if n * 2 <= sum(c.values()): continue
            lama = cocok.get(t)
            if lama and lama[0] == r and lama[2]: continue
            s = skor(seq(A, t, min(400, fung[t][0] // 4)), r)
            if s >= 0.5 and (not lama or not lama[2] or s >= lama[1]): cocok[t] = (r, s, True); ganti += 1
        if not ganti: break
    dipakai = Counter(b for b, _, _ in cocok.values())

    dv = defaultdict(Counter)
    for a, (b, s, satu) in cocok.items():
        if s < 0.85 or not satu or dipakai[b] > 1: continue
        n = min(400, fung[a][0] // 4)
        x, y = alamat_data(A, a, n), alamat_data(B, b, n + 40)
        for i, j in sejajar(a, b, n):
            if i in x and j in y: dv[x[i]][y[j]] += 1

    baris = []
    for a, (b, s, satu) in cocok.items():
        ragu = " ?" if s < 0.9 or not satu or dipakai[b] > 1 else ""
        baris.append((b, "F", s, fung[a][1], ragu, a))
    for a, c in dv.items():
        if not 0x80000000 <= a < 0x81800000: continue
        b, n = c.most_common(1)[0]; s = n / sum(c.values())
        induk = max((x for x in var if x <= a), default=0)
        nama = f"{var[induk][1]}+{a - induk:X}" if induk and a < induk + max(var[induk][0], 1) else f"data_{a:08X}"
        baris.append((b, "V", s, nama.removesuffix("+0"), " ?" if s < 0.9 else "", a))
    baris.sort()
    with open(p_out, "w") as f:
        for b, j, s, n, r, a in baris: f.write(f"{b:08X} {j} {s:.3f} {n} acuan={a:08X}{r}\n")
    print(f"fungsi cocok {len(cocok)} (persis {sum(s == 1 for _, s, _ in cocok.values())}), variabel {len(dv)}")
    for c in cari:
        ada = [l for l in baris if l[3] == c or f"{l[5]:08X}" == c.upper()]
        print("\n".join(f"{c}: {b:08X} {j} {s:.3f} {n}{r}" for b, j, s, n, r, a in ada) or f"{c}: TIDAK KETEMU")


if __name__ == "__main__":
    if len(sys.argv) < 5: sys.exit(__doc__)
    main(*sys.argv[1:])
