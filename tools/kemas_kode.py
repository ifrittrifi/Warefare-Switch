#!/usr/bin/env python3
"""Periksa kelengkapan hasil ekstrak disc, lalu kemas kode gamenya saja (bukan data game).
  python kemas_kode.py [folder ekstrak] [hasil.zip]
Nama dan ukuran tiap file dicocokkan dengan daftar isi disc (sys/fst.bin)."""
import os, struct, sys, zipfile
KODE = (".rel", ".dol", ".elf", ".rso", ".sel", ".str", ".map", ".csv", ".txt")


def daftar(d):
    """(path, ukuran) semua file di fst.bin"""
    u = lambda o: struct.unpack_from(">I", d, o)[0]
    n = u(8)
    if not 0 < n <= len(d) // 12: sys.exit("GAGAL: sys/fst.bin rusak")
    tumpuk, hasil = [("", n)], []
    for i in range(1, n):
        while len(tumpuk) > 1 and i >= tumpuk[-1][1]: tumpuk.pop()
        a, akhir = u(i * 12), u(i * 12 + 8)
        p = n * 12 + (a & 0xFFFFFF)
        path = tumpuk[-1][0] + d[p:d.index(b"\0", p)].decode("shift_jis", "replace")
        if a >> 24: tumpuk.append((path + "/", akhir))
        else: hasil.append((path, akhir))
    return hasil


def main(akar, zipnya):
    fst = os.path.join(akar, "sys", "fst.bin")
    if not os.path.isfile(fst): sys.exit(f"GAGAL: {fst} tidak ada. Beri folder hasil ekstrak yang benar.")
    isi = daftar(open(fst, "rb").read())
    rusak = []
    for path, z in isi:
        p = os.path.join(akar, "files", path)
        ada = os.path.getsize(p) if os.path.isfile(p) else -1
        if ada != z: rusak.append((path, z, ada))
    print(f"daftar disc: {len(isi)} file, {sum(z for _, z in isi) / 1048576:,.1f} MB")
    for path, z, ada in rusak[:30]:
        print(f"  {'HILANG' if ada < 0 else f'UKURAN SALAH ({ada:,})'}  {path}  seharusnya {z:,}")
    print("LENGKAP: semua file ada dan ukurannya cocok" if not rusak else f"TIDAK LENGKAP: {len(rusak)} file bermasalah")
    if any(p.lower().endswith(KODE) for p, _, _ in rusak): sys.exit("GAGAL: file kode ikut rusak, ulangi ekstrak")
    sementara = zipnya + ".tmp"
    with zipfile.ZipFile(sementara, "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(os.listdir(os.path.join(akar, "sys"))): z.write(os.path.join(akar, "sys", f), "sys/" + f)
        for path, _ in isi:
            if path.lower().endswith(KODE): z.write(os.path.join(akar, "files", path), "files/" + path)
        z.writestr("daftar_file.txt", "".join(f"{z_} {p}\n" for p, z_ in isi))
        z.writestr("rusak.txt", "".join(f"{p} {a} {b}\n" for p, a, b in rusak))
    os.replace(sementara, zipnya)
    print(f"SELESAI: {zipnya} ({os.path.getsize(zipnya) / 1048576:.1f} MB)")


if __name__ == "__main__":
    a = sys.argv[1:]
    main(os.path.expanduser(a[0] if a else "~/mw3"), a[1] if len(a) > 1 else "/storage/emulated/0/Download/MW3-kode.zip")
