#!/usr/bin/env python3
"""Periksa dan lengkapi folder game untuk kartu SD. Aman diulang: hanya file yang kurang yang disalin.
  python lengkapi_game.py            periksa, lalu salin yang kurang dari ~/mw3
  python lengkapi_game.py periksa    hanya periksa
  python lengkapi_game.py pindah     seperti salin, tapi file asal dihapus setelah salinannya cocok (hemat tempat)
Setelah itu boleh ditambah: [folder asal] [folder tujuan]"""
import os, shutil, struct, sys
ASAL, TUJUAN = "~/mw3", "/storage/emulated/0/Warefare-Switch/game"
MB = 1048576


def daftar(d):
    """(path, ukuran) semua file di fst.bin"""
    u = lambda o: struct.unpack_from(">I", d, o)[0]
    n = u(8) if len(d) > 12 else 0
    if not 0 < n <= len(d) // 12: return []
    tumpuk, hasil = [("", n)], []
    for i in range(1, n):
        while len(tumpuk) > 1 and i >= tumpuk[-1][1]: tumpuk.pop()
        a, z = u(i * 12), u(i * 12 + 8)
        p = n * 12 + (a & 0xFFFFFF)
        path = tumpuk[-1][0] + d[p:d.index(b"\0", p)].decode("shift_jis", "replace")
        if a >> 24: tumpuk.append((path + "/", z))
        else: hasil.append((path, z))
    return hasil


def baca_fst(akar):
    p = os.path.join(akar, "sys", "fst.bin")
    return daftar(open(p, "rb").read()) if os.path.isfile(p) else []


def ukuran(akar, path):
    p = os.path.join(akar, "files", path)
    return os.path.getsize(p) if os.path.isfile(p) else -1


def periksa(nama, akar, isi):
    kurang = [(p, z) for p, z in isi if ukuran(akar, p) != z]
    print(f"{nama}: {len(isi) - len(kurang)} dari {len(isi)} file benar  ({akar})")
    return kurang


def salin(dari, ke):
    os.makedirs(os.path.dirname(ke), exist_ok=True)
    try:
        shutil.copyfile(dari, ke + ".tmp")
        os.replace(ke + ".tmp", ke)
    finally:
        if os.path.exists(ke + ".tmp"): os.remove(ke + ".tmp")


def main(mode="salin", asal=ASAL, tujuan=TUJUAN):
    if mode not in ("salin", "periksa", "pindah"): sys.exit(__doc__)
    asal, tujuan = os.path.expanduser(asal), os.path.expanduser(tujuan)
    if os.path.realpath(asal) == os.path.realpath(tujuan): sys.exit("GAGAL: folder asal dan tujuan sama")
    isi = baca_fst(asal) or baca_fst(tujuan)
    if not isi: sys.exit(f"GAGAL: sys/fst.bin tidak ada di {asal} maupun {tujuan}")
    rusak_asal = {p for p, _ in periksa("ASAL  ", asal, isi)}
    kurang = periksa("TUJUAN", tujuan, isi)
    if mode != "periksa":
        fst = os.path.join(tujuan, "sys", "fst.bin")
        if not baca_fst(tujuan): salin(os.path.join(asal, "sys", "fst.bin"), fst)
        bisa = [(p, z) for p, z in kurang if p not in rusak_asal]
        perlu, sisa = sum(z for _, z in bisa) // MB, shutil.disk_usage(tujuan).free // MB
        if bisa: print(f"perlu {perlu} MB, sisa penyimpanan {sisa} MB")
        if mode == "salin" and perlu + 100 > sisa:
            sys.exit("BERHENTI: penyimpanan tidak cukup, belum ada yang disalin.\n"
                     "Kosongkan tempat, atau jalankan lagi dengan kata 'pindah' di belakangnya.")
        for i, (p, z) in enumerate(bisa, 1):
            print(f"[{i}/{len(bisa)}] {p}", flush=True)
            a, b = os.path.join(asal, "files", p), os.path.join(tujuan, "files", p)
            try: salin(a, b)
            except OSError as e: sys.exit(f"BERHENTI: {e.strerror}. Jalankan lagi untuk melanjutkan.")
            if ukuran(tujuan, p) != z: sys.exit(f"BERHENTI: salinan {p} tidak cocok")
            if mode == "pindah": os.remove(a)
        kurang = periksa("TUJUAN", tujuan, isi)
    if not kurang:
        if baca_fst(tujuan): print("LENGKAP: folder game siap disalin ke kartu SD")
        return
    print(f"BELUM LENGKAP: {len(kurang)} file")
    for p, z in kurang[:40]:
        print(f"  {'hilang' if ukuran(tujuan, p) < 0 else 'ukuran salah'}  {p}  {z / MB:.1f} MB" + ("  (di asal juga tidak ada)" if p in rusak_asal else ""))
    if len(kurang) > 40: print(f"  ... dan {len(kurang) - 40} lagi")
    if any(p in rusak_asal for p, _ in kurang): print("Sebagian file tidak ada di kedua folder: disc perlu diekstrak ulang.")


if __name__ == "__main__":
    main(*sys.argv[1:4])
