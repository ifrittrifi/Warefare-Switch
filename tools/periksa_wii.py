#!/usr/bin/env python3
"""Pemeriksa bahan port Wii (Langkah 1: kenali bahan).

Pakai:  python periksa_wii.py FOLDER_HASIL_EKSTRAK [laporan.txt]

Hanya membaca. Laporan berisi statistik, bukan kode game.
Angka instruksi adalah hasil sapuan linear: data di dalam section kode
bisa ikut terhitung, jadi anggap sebagai perkiraan.
"""
import os
import re
import struct
import sys
from array import array
from collections import Counter

# Opcode utama yang sah di Broadway (PowerPC 750 + paired single).
SAH = {3, 4, 7, 8, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 23, 24, 25,
       26, 27, 28, 29, 31, *range(32, 58), 59, 60, 61, 63}

PETUNJUK = {
    "Bink": rb"Bink|BINK|\.bik",
    "THP": rb"THPPlayer|THPSimple|\.thp",
    "Mobiclip": rb"Mobiclip|MobiClip",
    "FMOD": rb"FMOD",
    "Wwise": rb"Wwise|AkSoundEngine",
    "NintendoWare": rb"NW4R|nw4r",
    "Havok": rb"Havok|hkp[A-Z]",
    "Lua": rb"Lua 5\.",
    "zlib": rb"(?:in|de)flate \d\.\d",
}


def baca_dol(path):
    with open(path, "rb") as f:
        d = f.read()
    if len(d) < 0x100:
        raise ValueError("berkas terlalu kecil untuk DOL")
    h = struct.unpack(">57I", d[:0xE4])
    seksi = []
    for i in range(18):
        off, alamat, ukuran = h[i], h[18 + i], h[36 + i]
        if not ukuran:
            continue
        if off < 0x100 or off + ukuran > len(d) or alamat < 0x80000000:
            raise ValueError("header DOL tidak masuk akal (berkas rusak/terenkripsi?)")
        seksi.append(("text" if i < 7 else "data", i if i < 7 else i - 7,
                      off, alamat, ukuran))
    if not any(s[0] == "text" for s in seksi):
        raise ValueError("tidak ada section kode")
    return d, seksi, h[54], h[55], h[56]


def periksa_dol(path, tulis):
    d, seksi, bss, ubss, entry = baca_dol(path)
    tulis(f"ukuran {len(d):,} byte   entry 0x{entry:08X}   "
          f"bss 0x{bss:08X} + 0x{ubss:X}")
    for jenis, n, off, alamat, uk in seksi:
        tulis(f"  {jenis}{n:<2} 0x{alamat:08X}-0x{alamat + uk:08X}  "
              f"{uk:>10,} byte  offset 0x{off:X}")

    kode = [s for s in seksi if s[0] == "text"]

    def dalam_kode(a):
        return any(s[3] <= a < s[3] + s[4] for s in kode)

    c, target, asing = Counter(), {entry}, Counter()
    total = 0
    for _, _, off, alamat, uk in kode:
        w = array("I", d[off:off + uk // 4 * 4])
        if sys.byteorder == "little":
            w.byteswap()
        total += len(w)
        for i, x in enumerate(w):
            op = x >> 26
            if op == 18:
                if x & 1:
                    li = x & 0x03FFFFFC
                    if li & 0x02000000:
                        li -= 0x04000000
                    t = (li if x & 2 else alamat + i * 4 + li) & 0xFFFFFFFF
                    c["bl"] += 1
                    if dalam_kode(t):
                        target.add(t)
            elif op == 4:
                c["ps"] += 1
                if (x >> 1) & 0x3FF == 1014:
                    c["dcbz_l"] += 1
            elif op in (56, 57, 60, 61):
                c["psq"] += 1
            elif op == 19:
                if x == 0x4E800420:
                    c["bctr"] += 1
                elif x == 0x4E800421:
                    c["bctrl"] += 1
                elif x == 0x4E800021:
                    c["blrl"] += 1
            elif op == 31 and (x >> 1) & 0x3FF == 982:
                c["icbi"] += 1
            elif x and op not in SAH:
                asing[op] += 1

    tulis(f"instruksi                      {total:,}")
    tulis(f"fungsi (tujuan bl unik)        {len(target):,}  (batas bawah)")
    tulis(f"panggilan langsung (bl)        {c['bl']:,}")
    tulis(f"panggilan tak langsung         {c['bctrl'] + c['blrl']:,}")
    tulis(f"lompatan bctr (tabel switch)   {c['bctr']:,}")
    tulis(f"paired single hitung / muat    {c['ps']:,} / {c['psq']:,}")
    tulis(f"dcbz_l (locked cache)          {c['dcbz_l']:,}")
    tulis(f"icbi (petunjuk kode dimuat)    {c['icbi']:,}")
    tulis(f"kata dengan opcode tidak sah   {sum(asing.values()):,}"
          + (f"  {dict(asing.most_common(5))}" if asing else ""))

    sdk = sorted(set(re.findall(rb"<< ?RVL_SDK[^\x00\r\n>]{0,100}>>", d)))
    tulis(f"library RVL_SDK terdeteksi     {len(sdk)}")
    for s in sdk:
        tulis("  " + " ".join(s.decode("ascii", "replace").split()))
    ada = [n for n, p in PETUNJUK.items() if re.search(p, d)]
    tulis("petunjuk middleware            " + (", ".join(ada) or "tidak ada"))


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    akar = sys.argv[1]
    keluar = sys.argv[2] if len(sys.argv) > 2 else "laporan-wii.txt"
    baris = []

    def tulis(s=""):
        print(s)
        baris.append(s)

    if not os.path.isdir(akar):
        sys.exit(f"Folder tidak ada: {akar}")

    berkas = []
    for r, _, fs in os.walk(akar):
        for f in fs:
            p = os.path.join(r, f)
            berkas.append((os.path.relpath(p, akar), os.path.getsize(p), p))
    berkas.sort()

    tulis("LAPORAN BAHAN PORT WII")
    for rel, _, p in berkas:
        if os.path.basename(rel).lower() == "boot.bin":
            with open(p, "rb") as f:
                b = f.read(0x60)
            if len(b) == 0x60:
                tulis(f"ID {b[:6].decode('ascii', 'replace')}  disc {b[6]}  "
                      f"revisi {b[7]}  "
                      f"{b[0x20:].split(bytes(1))[0].decode('ascii', 'replace')}")

    dol = [b for b in berkas if b[0].lower().endswith(".dol")]
    if not dol:
        tulis("PERINGATAN: tidak ada berkas .dol. Folder salah atau ekstrak gagal.")
    for rel, _, p in dol:
        tulis()
        tulis(f"== {rel}")
        try:
            periksa_dol(p, tulis)
        except (ValueError, struct.error) as e:
            tulis(f"GAGAL: {e}")

    modul = [b for b in berkas
             if b[0].lower().endswith((".rel", ".rso", ".sel", ".elf"))]
    tulis()
    tulis(f"== Modul kode tambahan: {len(modul)}")
    for rel, uk, _ in modul[:40]:
        tulis(f"  {uk:>12,}  {rel}")

    peta = [b for b in berkas if b[0].lower().endswith((".map", ".sym"))]
    tulis(f"== Berkas simbol: {len(peta)}")
    for rel, uk, _ in peta[:20]:
        tulis(f"  {uk:>12,}  {rel}")

    ext = {}
    for rel, uk, _ in berkas:
        e = os.path.splitext(rel)[1].lower() or "(tanpa)"
        n, t = ext.get(e, (0, 0))
        ext[e] = (n + 1, t + uk)
    tulis()
    tulis(f"== Data: {len(berkas):,} berkas, "
          f"{sum(b[1] for b in berkas) / 1048576:,.1f} MB")
    for e, (n, t) in sorted(ext.items(), key=lambda k: -k[1][1])[:20]:
        tulis(f"  {e:<10} {n:>6} berkas  {t / 1048576:>9,.1f} MB")
    tulis("Terbesar:")
    for rel, uk, _ in sorted(berkas, key=lambda b: -b[1])[:15]:
        tulis(f"  {uk / 1048576:>9,.1f} MB  {rel}")

    with open(keluar, "w", encoding="utf-8") as f:
        f.write("\n".join(baris) + "\n")
    print(f"\nTersimpan: {keluar}")


if __name__ == "__main__":
    main()
