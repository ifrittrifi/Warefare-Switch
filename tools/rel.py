#!/usr/bin/env python3
"""Baca modul REL (kode game MW3 ada di sini, bukan di main.dol) dan gabungkan dengan main.dol.
  rel.py <main.dol> <game.rel>                       laporan modul
  rel.py <main.dol> <game.rel> <alamat> <gabung.dol>  tautkan di alamat itu; hasilnya untuk buat_peta.py
Modul ditautkan game dengan OSLinkFixed (0x800B2DB0): BSS ditaruh di fixSize, menimpa tabel relokasi yang sudah tidak dipakai.
RelFile.cs milik WiiCompiled ditambal patch_wc.py dengan aturan yang sama."""
import struct, sys
from collections import Counter
u32 = lambda b, o: struct.unpack_from(">I", b, o)[0]
u16 = lambda b, o: struct.unpack_from(">H", b, o)[0]
JENIS = {0: "NONE", 1: "ADDR32", 2: "ADDR24", 3: "ADDR16", 4: "ADDR16_LO", 5: "ADDR16_HI", 6: "ADDR16_HA", 7: "ADDR14",
         10: "REL24", 11: "REL14", 201: "NOP", 202: "SECT", 203: "STOP"}
DIDUKUNG = {0, 1, 4, 6, 10, 201, 202, 203}      # yang ditangani penerjemah


def rata(v, n): return (v + n - 1) & ~(n - 1)


class Rel:
    def __init__(self, d):
        self.d = d
        self.id, n, tabel, self.versi = u32(d, 0), u32(d, 12), u32(d, 16), u32(d, 28)
        if not (1 <= self.versi <= 3 and 0 < n < 256 and tabel + n * 8 <= len(d)): raise ValueError("bukan berkas REL")
        self.bss, imp, uimp = u32(d, 32), u32(d, 40), u32(d, 44)
        rbss = (u32(d, 0x44) if self.versi > 1 else 0) or 32
        if self.versi < 3: raise ValueError("modul tanpa fixSize belum ditangani")
        self.fix, self.rata_muat = u32(d, 0x48), u32(d, 0x40)
        self.awal_bss = rata(self.fix, rbss)
        self.total = max(len(d), self.awal_bss + self.bss)
        self.seksi, pos = [], self.awal_bss      # (offset, ukuran, kode, bss)
        for i in range(n):
            o, z = u32(d, tabel + i * 8), u32(d, tabel + i * 8 + 4)
            isbss = not o & ~1 and z > 0
            self.seksi.append((pos if isbss else o & ~1, z, bool(o & 1), isbss))
            if isbss: pos += z
        self.impor = [(u32(d, imp + i), u32(d, imp + i + 4)) for i in range(0, uimp, 8)]
        self.titik = {k: (d[0x30 + i], u32(d, 0x34 + i * 4)) for i, k in enumerate(("prolog", "epilog", "unresolved"))}

    def relokasi(self):
        """(modul, jenis, offset tujuan di berkas, section simbol, addend)"""
        for mod, p in self.impor:
            sek = pos = 0
            while True:
                delta, j, s, add = struct.unpack_from(">HBBI", self.d, p); p += 8
                if j == 203: break
                if j == 202: sek, pos = s, 0; continue
                pos += delta
                yield mod, j, self.seksi[sek][0] + pos, s, add

    def taut(self, basis):
        m = bytearray(self.d) + bytes(self.total - len(self.d))
        for mod, j, o, s, add in self.relokasi():
            if j in (0, 201): continue
            if mod not in (0, self.id): raise ValueError(f"merujuk modul lain: {mod}")
            t = add if mod == 0 else basis + self.seksi[s][0] + add
            if j == 1: struct.pack_into(">I", m, o, t & 0xFFFFFFFF)
            elif j in (3, 4): struct.pack_into(">H", m, o, t & 0xFFFF)
            elif j == 5: struct.pack_into(">H", m, o, t >> 16 & 0xFFFF)
            elif j == 6: struct.pack_into(">H", m, o, t + 0x8000 >> 16 & 0xFFFF)
            elif j in (10, 11):
                mask, jauh = (0x3FFFFFC, 1 << 25) if j == 10 else (0xFFFC, 1 << 15)
                r = t - (basis + o)
                if not -jauh <= r < jauh: raise ValueError(f"cabang terlalu jauh di 0x{basis + o:08X}: pilih alamat muat lain")
                struct.pack_into(">I", m, o, u32(m, o) & ~mask & 0xFFFFFFFF | r & mask)
            else: raise ValueError(f"relokasi {JENIS.get(j, j)} belum ditangani")
        m[self.fix:] = bytes(len(m) - self.fix)
        return bytes(m)


def akhir_dol(d):
    a = [u32(d, 0x48 + i * 4) + u32(d, 0x90 + i * 4) for i in range(18) if u32(d, 0x90 + i * 4)]
    return max(a + [u32(d, 0xD8) + u32(d, 0xDC)])


def gabung(dol, rel, basis):
    """DOL semu: section asli ditambah section REL yang sudah ditautkan (tanpa BSS REL)."""
    if basis % max(rel.rata_muat, 32): raise ValueError(f"alamat muat harus kelipatan 0x{max(rel.rata_muat, 32):X}")
    if basis < akhir_dol(dol): raise ValueError(f"alamat muat menimpa main.dol (berakhir di 0x{akhir_dol(dol):08X})")
    m = rel.taut(basis)
    teks, data = [], []
    for i in range(18):
        o, a, z = (u32(dol, x + i * 4) for x in (0, 0x48, 0x90))
        if z: (teks if i < 7 else data).append((a, dol[o:o + z]))
    ada = [x for x in rel.seksi if x[1] and not x[3]]
    teks += [(basis + o, m[o:o + z]) for o, z, kode, _ in ada if kode]
    d = [x for x in ada if not x[2]]          # digabung jadi satu: DOL hanya punya 11 tempat data
    if d:
        a, b = min(x[0] for x in d) & ~3, max(x[0] + x[1] for x in d)
        if any(a < o + z and o < b for o, z, kode, _ in ada if kode):
            data += [(basis + o, m[o:o + z]) for o, z, _, _ in d]
        else: data.append((basis + a, m[a:b]))
    if len(teks) > 7 or len(data) > 11: raise ValueError("section terlalu banyak untuk satu DOL")
    kepala, isi = bytearray(256), b""
    for daftar, geser in ((teks, 0), (data, 7)):
        for i, (a, b) in enumerate(daftar, geser):
            for x, v in ((0, 256 + len(isi)), (0x48, a), (0x90, len(b))): struct.pack_into(">I", kepala, x + i * 4, v)
            isi += b + bytes(-len(b) % 32)
    kepala[0xD8:0xE4] = dol[0xD8:0xE4]
    return bytes(kepala) + isi


def laporan(dol, r):
    print(f"modul {r.id} versi {r.versi}, {len(r.d):,} byte + BSS {r.bss:,} = {r.total:,} byte di memori")
    print(f"main.dol berakhir di 0x{akhir_dol(dol):08X}")
    for i, (o, z, kode, isbss) in enumerate(r.seksi):
        if z: print(f"  section {i:<2} {'kode' if kode else 'bss ' if isbss else 'data'} offset 0x{o:06X} ukuran {z:,}")
    print("  " + ", ".join(f"{k} section {s}+0x{o:X}" for k, (s, o) in r.titik.items()))
    c, ke_dol = Counter(), set()
    for mod, j, o, s, add in r.relokasi():
        c[mod, j] += 1
        if mod == 0 and j == 10: ke_dol.add(add)
    for (mod, j), n in sorted(c.items()):
        print(f"  ke {'main.dol' if mod == 0 else 'diri sendiri' if mod == r.id else f'modul {mod}'}: {JENIS.get(j, j)} {n:,}"
              + ("" if j in DIDUKUNG else "  <- BELUM DIDUKUNG PENERJEMAH"))
    print(f"  fungsi main.dol yang dipanggil: {len(ke_dol):,}")


if __name__ == "__main__":
    if len(sys.argv) not in (3, 5): sys.exit(__doc__)
    dol, r = open(sys.argv[1], "rb").read(), Rel(open(sys.argv[2], "rb").read())
    laporan(dol, r)
    if len(sys.argv) == 5: open(sys.argv[4], "wb").write(gabung(dol, r, int(sys.argv[3], 16)))
