#!/usr/bin/env python3
"""Kemas potongan data game yang dibutuhkan simulasi. Dijalankan di Termux.
  python kemas_data.py [folder ekstrak] [daftar.txt]
Hasil: Download/MW3-data<tahap>-<nomor>.zip, masing-masing di bawah 25 MB. File aslinya tidak diubah.
daftar.txt (untuk tahap berikutnya): "tahap N" lalu "path awal panjang" per baris; panjang 0 = sampai habis."""
import os, sys, zipfile
MB = 1 << 20
BATAS = 24 * MB
TAHAP = "1"
DAFTAR = """
images/nintendo_logo.iwi 0 0
images/strapa_640x480_english.iwi 0 0
images/strapb_640x480_english.iwi 0 0
images/zap_bh_english.iwi 0 0
code_pre_gfx.ff 0 0
code_post_gfx.ff 0 0
patch.ff 0 0
development.ff 0 0
common.ff 0 0
common_sp.ff 0 0
common_ingame_controls.ff 0 0
common_level_temp.ff 0 0
ui.ff 0 0
prologue.ff 0 0
prologue_loose.ff 0 0
prologue_temp.ff 0 0
common.pak 0 0
development.pak 0 0
patch.pak 0 0
prologue.pak 0 0
video/black.bik 0 0
video/default.bik 0 0
video/startup.bik 0 2097152
video/prologue_select_load.bik 0 2097152
video/sp_ny_manhattan_load.bik 0 2097152
sound.pak 0 4194304
voice.pak 0 2097152
highmip.pak 0 4194304
ny_manhattan_a_loose.ff 0 0
ny_manhattan_a_temp.ff 0 0
ny_manhattan_a.ff 0 0
ny_manhattan_a.pak 0 0
"""


def main(akar, berkas=None, keluar=None):
    keluar = keluar or "/storage/emulated/0/Download"
    tahap, minta = TAHAP, []
    for l in (open(berkas).read() if berkas else DAFTAR).splitlines():
        c = l.split()
        if not c or c[0].startswith("#"): continue
        if c[0] == "tahap": tahap = c[1]; continue
        minta.append((c[0], int(c[1]), int(c[2])))
    potong, kurang = [], []
    for path, a, n in minta:
        p = os.path.join(akar, "files", path)
        if not os.path.isfile(p): kurang.append(path); continue
        z = os.path.getsize(p)
        akhir = min(z, a + n) if n else z
        while a < akhir:                          # potongan 8 MB supaya pembagian zip rapi dan memori HP tidak habis
            b = min(akhir, a + 8 * MB); potong.append((p, path, a, b, z)); a = b
    if kurang: sys.exit("GAGAL, file tidak ada: " + ", ".join(kurang) + f"\nPeriksa foldernya: {akar}")
    hasil, i, z = [], 0, None
    for p, path, a, b, besar in potong:
        with open(p, "rb") as f: f.seek(a); d = f.read(b - a)
        if z is None or os.path.getsize(hasil[-1]) + len(d) > BATAS:
            if z: z.close()
            i += 1; hasil.append(os.path.join(keluar, f"MW3-data{tahap}-{i}.zip"))
            z = zipfile.ZipFile(hasil[-1], "w", zipfile.ZIP_DEFLATED)
        z.writestr(f"{path}@{a}@{besar}", d); z.fp.flush()
    if z: z.close()
    for h in hasil: print(f"{os.path.basename(h)}  {os.path.getsize(h) / MB:.1f} MB")
    print(f"SELESAI: kirim {len(hasil)} file itu dari folder Download ke chat")


if __name__ == "__main__":
    a = sys.argv[1:]
    main(os.path.expanduser(a[0] if a else "~/mw3"), *a[1:3])
