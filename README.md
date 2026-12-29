# Warefare-Switch

Port Call of Duty: Modern Warfare 3 (Wii, USA) ke Nintendo Switch lewat rekompilasi statis.
Acuan: Inazuma-Switch (alamat SDK) dan Carbon-Switch (alat). Perender: MesaBO2-Switch.
**Repo ini harus tetap private: akan berisi kode game dari disc sendiri.**

Status: alat siap, `main.dol` belum ada. Belum ada runtime, simulasi, atau NRO.

| Berkas | Guna |
|---|---|
| `tools/ambil_data.sh` | Termux: ekstrak RVZ, kemas kode game dan daftar file (`MW3-kode.zip`) |
| `tools/periksa_wii.py` | laporan bahan: ukuran kode, versi SDK, middleware, modul tambahan |
| `tools/siapkan.py` | dari `main.dol`: alamat SDK, peta fungsi, `mw3.yml`, `alamat-draf.txt` |
| `tools/cari_simbol.py`, `buat_peta.py` | dipakai `siapkan.py` |
| `tools/patch_wc.py`, `periksa_terjemahan.py`, `susun_panggilan.py` | dipakai workflow `translate` |

## Tahap

- [x] 1. Alat ekstrak dan pemeriksa
- [ ] 2. `main.dol` masuk, `siapkan.py`, workflow `translate` lulus
- [ ] 3. Runtime dan alamat MW3, simulasi sampai menu
- [ ] 4. Kontrol, suara, video
- [ ] 5. Satu misi campaign di simulasi
- [ ] 6. Boot dan ukur di Switch

## Ketepatan pencarian alamat

Diuji dengan acuan Inazuma terhadap alamat yang sudah diketahui: hook 29 dari 32 benar di Basara2, 29 dari 35 di Carbon.
Peta fungsi otomatis menemukan 27.794 dari 27.858 fungsi Carbon, dengan 605 berlebih. Yang bertanda `periksa` atau
`cari-manual` di `alamat-draf.txt` wajib dilihat di disassembly.
