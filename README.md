# Warefare-Switch

Port Call of Duty: Modern Warfare 3 (Wii, USA) ke Nintendo Switch lewat rekompilasi statis.
Acuan: Inazuma-Switch (alamat SDK) dan Carbon-Switch (alat). Perender: MesaBO2-Switch.
**Repo ini harus tetap private: akan berisi kode game dari disc sendiri.**

Status: alat siap, `main.dol` dan `game.rel` belum ada. Belum ada runtime, simulasi, atau NRO.

| Berkas | Guna |
|---|---|
| `tools/ambil_data.sh` | Termux: ekstrak RVZ, kemas kode game dan daftar file (`MW3-kode.zip`) |
| `tools/kemas_kode.py` | cocokkan hasil ekstrak dengan `fst.bin`, kemas kode saja |
| `tools/periksa_wii.py` | laporan bahan: ukuran kode, versi SDK, middleware, modul tambahan |
| `tools/siapkan.py` | dari `main.dol`: alamat SDK, peta fungsi, `mw3.yml`, `alamat-draf.txt` |
| `tools/rel.py` | baca modul REL dan tautkan dengan `main.dol` |
| `tools/cari_simbol.py`, `buat_peta.py` | dipakai `siapkan.py` |
| `tools/patch_wc.py`, `periksa_terjemahan.py`, `susun_panggilan.py` | dipakai workflow `translate` |

## Bahan (SM8E52, revisi 0)

`main.dol` (1,5 MB) hanya pemuat, SDK Desember 2009, dan pustaka. Kode gamenya di tiga modul:

| Modul | Dugaan isi |
|---|---|
| `iw5_revf_rel.rel` | campaign; target pertama, disimpan di repo sebagai `game.rel` |
| `iw5mp_revf_rel.rel` | multiplayer |
| `iw5so_revf_rel.rel` | Spec Ops / Survival |

Satu build hanya memuat satu modul. Video memakai Bink (`.bik`), bukan THP.

## Tahap

- [x] 1. Alat ekstrak dan pemeriksa
- [ ] 2. `main.dol` dan `game.rel` masuk, alamat muat modul dipastikan, `siapkan.py`, workflow `translate` lulus
- [ ] 3. Runtime dan alamat MW3, simulasi sampai menu
- [ ] 4. Kontrol, suara, video
- [ ] 5. Satu misi campaign di simulasi
- [ ] 6. Boot dan ukur di Switch

## Ketepatan pencarian alamat

Diuji dengan acuan Inazuma terhadap alamat yang sudah diketahui: hook 29 dari 32 benar di Basara2, 29 dari 35 di Carbon.
Peta fungsi otomatis menemukan 27.794 dari 27.858 fungsi Carbon, dengan 605 berlebih. Yang bertanda `periksa` atau
`cari-manual` di `alamat-draf.txt` wajib dilihat di disassembly.
