#!/usr/bin/env python3
"""Siapkan main.dol untuk penerjemah: alamat SDK, peta fungsi, setelan, dan daftar alamat runtime.
  siapkan.py <main.dol> <folder Inazuma-Switch> [game.rel alamat_muat]
Kode game MW3 ada di game.rel; alamat_muat = tempat main.dol menaruhnya di memori.
Acuan: Inazuma-Switch (SDK Wii Agustus 2010, punya ELF bersimbol dan runtime yang sudah jalan).
Hasil di akar repo: mw3-simbol.txt, mw3-map.txt, mw3.yml, alamat-draf.txt."""
import glob, os, re, sys, tempfile
akar = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import buat_peta, cari_simbol, rel as modul

YML = """schema_version: 1
workspace_root: ../..

project:
  id: mw3
  display_name: Call of Duty Modern Warfare 3 (Wii, USA)

memory:
  base: 0x80000000
  size: 0x%08X
  sda_base: 0x%08X    # r13
  sda2_base: 0x%08X   # r2

inputs:
  dol:
    path: "%%RECOMP_GENERIC_DOL%%"
%s
translation:
  function_map:
    path: projects/mw3/mw3-map.txt
  allow_unsupported_instructions: false

runtime:
  native_abi_directories: []
  # Folder kosong. Bawaannya daftar fungsi pengganti Mario Kart Wii, yang alamatnya di game ini milik fungsi lain.
  native_registration_root: projects/mw3/native/src

output:
  root: build/mw3
  functions: functions
  runtime_config: RuntimeConfig.h
  data_initializer: data_sections_init.cpp
  base_manifest: base/base_manifest.json
"""


def main(dol, acuan, rel=None, muat=None):
    out = lambda n: os.path.join(akar, n)
    d = open(dol, "rb").read()
    cari_simbol.main(f"{acuan}/game/sys/main.dol", f"{acuan}/game/files/InazumaWii.elf", dol, out("mw3-simbol.txt"))
    blok, ukuran = "", 0x01800000
    with tempfile.TemporaryDirectory() as t:
        sumber = dol
        if rel:
            r, muat = modul.Rel(open(rel, "rb").read()), int(muat, 16)
            modul.laporan(d, r)
            sumber = os.path.join(t, "gabung.dol")
            open(sumber, "wb").write(modul.gabung(d, r, muat))
            blok = f"  rel:\n    path: \"%RECOMP_GAME_REL%\"\n    load_address: 0x{muat:08X}\n"
            if muat + r.total > 0x81800000: sys.exit("modul melewati ujung MEM1: penerjemah dan runtime belum menangani ini")
        buat_peta.main(sumber, out("mw3-map.txt"), out("mw3-simbol.txt"))
    k = cari_simbol.Kode(d)
    if not k.r13 or not k.r2: sys.exit("r13/r2 tidak ketemu di __init_registers: isi mw3.yml dengan tangan")
    open(out("mw3.yml"), "w").write(YML % (ukuran, k.r13, k.r2, blok))

    # alamat yang dipakai runtime acuan -> alamat di game ini
    calon = {}
    for l in open(out("mw3-simbol.txt")):
        c = l.split()
        calon[int(re.search(r"acuan=(\w+)", l)[1], 16)] = (c[0], c[2], l.rstrip().endswith("?"))
    minta = [("hook", n, int(a, 16)) for f in sorted(glob.glob(f"{acuan}/runtime/*.inc"))
             for a, n in re.findall(r'(?:TRACE|SKIP)\(([0-9A-F]{8}), *"([^"]+)"', open(f).read())]
    minta += [("alamat.h", n, int(a, 16)) for n, a in re.findall(r"(k\w+)\s*=\s*0x([0-9A-Fa-f]{8})", open(f"{acuan}/runtime/alamat.h").read())]
    baris, n = [], [0, 0, 0]
    for j, nama, a in minta:
        if a < 0x80003000: continue             # low memory: sama di semua game
        if j == "hook" and a < cari_simbol.BATAS: continue   # kode milik game acuan
        b, s, ragu = calon.get(a, ("--------", "0", True))
        st = 2 if b[0] == "-" else 1 if ragu else 0
        n[st] += 1
        baris.append(f"{('pasti', 'periksa', 'cari-manual')[st]:<12} {b} {s:<6} {j:<9} {nama}")
    open(out("alamat-draf.txt"), "w").write("\n".join(sorted(baris, reverse=True)) + "\n")
    print(f"alamat runtime: {n[0]} pasti, {n[1]} perlu diperiksa, {n[2]} dicari manual")


if __name__ == "__main__":
    if len(sys.argv) not in (3, 5): sys.exit(__doc__)
    main(*sys.argv[1:])
