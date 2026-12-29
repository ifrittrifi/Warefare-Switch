#!/usr/bin/env python3
"""Cari awal semua fungsi di main.dol dan tulis peta untuk WiiCompiled.
  buat_peta.py <main.dol> <peta.txt> [simbol.txt dari cari_simbol.py]
Kode ditelusuri berurutan: fungsi berakhir pada instruksi penutup yang tidak dilompati cabang atau tabel switch."""
import bisect, struct, sys
u32 = lambda b, o: struct.unpack_from(">I", b, o)[0]


def peta(d):
    seg = [(u32(d, i*4), u32(d, 0x48+i*4), u32(d, 0x90+i*4), i < 7) for i in range(18) if u32(d, 0x90+i*4)]
    w, data = {}, {}
    for o, a, z, teks in seg:
        (w if teks else data).update(zip(range(a, a + z//4*4, 4), struct.unpack_from(">%dI" % (z//4), d, o)))
    rentang = sorted((a, a + z//4*4) for o, a, z, t in seg if t)

    def cabang(x, a):
        op = x >> 26
        if op == 18: t = x & 0x3FFFFFC; t -= (t & 0x2000000) << 1
        elif op == 16: t = x & 0xFFFC; t -= (t & 0x8000) << 1
        else: return None
        return (t if x & 2 else a + t) & 0xFFFFFFFF
    panggil = {cabang(x, a) for a, x in w.items() if x >> 26 in (16, 18) and x & 1}
    panggil = {t for t in panggil if t in w}
    urut = sorted(panggil)

    def tabel(a, awal):
        """Isi tabel lompat untuk bctr di a: lis/addi di belasan instruksi sebelumnya, lalu lwzx."""
        hi, basis = {}, []
        for p in range(max(awal, a - 0x60), a, 4):
            x = w[p]; op, r, s, imm = x >> 26, x >> 21 & 31, x >> 16 & 31, x & 0xFFFF
            if op == 15 and s == 0: hi[r] = imm << 16
            elif op == 14 and s in hi: basis.append(hi[s] + (imm ^ 0x8000) - 0x8000)
            elif op == 32 and s in hi: basis.append(hi[s] + (imm ^ 0x8000) - 0x8000)
        for b in basis:
            t, q = [], b
            while q in data and data[q] in w and abs(data[q] - a) < 0x20000: t.append(data[q]); q += 4
            if len(t) >= 2: return t
        return []

    fungsi, dalam = [], set()
    for lo, hi in rentang:
        a = lo
        while a < hi:
            if w[a] == 0: a += 4; continue
            awal = jauh = a
            i = bisect.bisect_right(urut, awal)
            batas = urut[i] if i < len(urut) else hi     # fungsi berikutnya yang pasti
            while a < hi:
                x = w[a]; op = x >> 26; t = cabang(x, a)
                if op == 18 and not x & 1 and t is not None and a < t and jauh <= a:
                    # `b` maju di ujung alur: bagian fungsi hanya bila sesudah tujuannya ada cabang balik ke celahnya
                    # (loop yang syaratnya di bawah). Selain itu lompatan ke fungsi lain.
                    if not any(a < (cabang(w[q], q) or 0) < t for q in range(t, min(batas, hi, t + 0x2000), 4)
                               if w[q] >> 26 in (16, 18) and not w[q] & 1): t = None
                if t is not None and not x & 1 and awal <= t < min(batas, awal + 0x20000) and t > jauh: jauh = t
                tutup = x in (0x4E800020, 0x4C000064) or (op == 18 and not x & 1)
                if x == 0x4E800420:
                    tb = [t for t in tabel(a, awal) if awal < t < hi]
                    dalam.update(tb)
                    if tb: jauh = max(jauh, max(tb))
                    if tb and jauh >= batas:
                        i = bisect.bisect_right(urut, jauh); batas = urut[i] if i < len(urut) else hi
                    tutup = True
                a += 4
                if a >= batas or (tutup and a > jauh): break
            fungsi.append(awal)
    f = set(fungsi) | panggil
    # pointer (di data, atau dirakit lis + addi) yang menunjuk tepat sesudah penutup dan bukan isi tabel lompat
    kode = set()
    for a, x in w.items():
        if x >> 26 != 15 or x >> 16 & 31: continue
        r = x >> 21 & 31
        for p in range(a + 4, a + 100, 4):
            y = w.get(p, 0)
            if y >> 26 == 14 and y >> 16 & 31 == r: kode.add((x & 0xFFFF) * 65536 + ((y & 0xFFFF) ^ 0x8000) - 0x8000)
            if y >> 26 == 15 and y >> 21 & 31 == r: break
    def penutup(x): return x in (0, 0x60000000, 0x4E800020, 0x4E800420, 0x4C000064) or x & 0xFC000001 == 0x48000000
    tambah = {v for v in (*data.values(), *kode) if v in w and w[v] and v not in f and v not in dalam and penutup(w.get(v - 4, 0))}
    return f, tambah, rentang


def main(p, out, sim=None):
    f, tambah, rentang = peta(open(p, "rb").read())
    nama = {}
    if sim:
        for l in open(sim):
            c = l.split()
            if c[1] == "F" and not l.rstrip().endswith("?"): nama[int(c[0], 16)] = c[3]
    semua = sorted(f | tambah)
    pakai, baris = set(), []
    for a in semua:
        n = "".join(ch if ch.isalnum() or ch == "_" else "_" for ch in nama.get(a, "fn_%08X" % a))
        if n in pakai: n = "fn_%08X" % a
        pakai.add(n); baris.append("%08x %s\n" % (a, n))
    open(out, "w").writelines(baris)
    print(len(semua), "fungsi,", len(tambah), "dari pointer data")

if __name__ == "__main__": main(*sys.argv[1:])
