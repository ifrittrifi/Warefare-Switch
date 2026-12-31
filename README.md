# Warefare-Switch

Port Call of Duty: Modern Warfare 3 (Wii, USA) ke Nintendo Switch lewat rekompilasi statis.
Acuan: Inazuma-Switch (alamat SDK) dan Carbon-Switch (alat). Perender: MesaBO2-Switch.
**Repo ini harus tetap private: akan berisi kode game dari disc sendiri.**

Status: di Switch (build f3fe368, `profil` menyala) misi pertama "Black Tuesday" berjalan 18-35 fps, rata-rata sekitar 27; yang membatasi adalah CPU game.

| Berkas | Guna |
|---|---|
| `tools/ambil_data.sh` | Termux: ekstrak RVZ, kemas kode game dan daftar file (`MW3-kode.zip`) |
| `tools/kemas_kode.py` | cocokkan hasil ekstrak dengan `fst.bin`, kemas kode saja |
| `runtime/`, `sim/` | pengganti perangkat Wii dan simulasi PC (`tools/sim_lokal.sh <WiiCompiled> <Vulkan-Headers/include> <folder kerja>`) |
| `tools/kemas_data.py`, `susun_data.py` | kemas potongan data game di Termux, susun untuk simulasi |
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

### Alamat muat modul campaign: `0x8036C000`, BSS `0x806FA600`-`0x8094BB34`

Dihitung dari pemuat di `main.dol` (0x80010EE4) dan sama dengan yang terjadi di simulasi; belum diukur di konsol:

| Langkah | MEM1 arena lo |
|---|---|
| OSInit (0x800AB0F0), dengan 0x80000030 dan 0x8000310C nol dan flag debug 0 | 0x8024A880 |
| `iw5launcher_revf.str`, 121 byte | 0x8024A900 |
| tekstur kursor 64x64 CMPR (0x8000F390) | 0x8024B100 |
| FIFO GX campaign 0x120000 (0x8000EF04, tabel 0x80144180) | 0x8036B100 |
| dibulatkan ke 0x1000 (0x800118B0) | **0x8036C000** |

Runtime memeriksa alamat ini saat OSLinkFixed (0x800B2DB0) dan berhenti dengan pesan jelas bila berbeda.
MP dan SO memakai FIFO 0x89800, jadi alamatnya 0x802D5000 (belum dicoba).

Mengulang `siapkan.py`: `python3 tools/siapkan.py main.dol <Inazuma-Switch> game.rel 0x8036C000`

## Lewati video

Tombol **+** melewati video pembuka, prolog, dan video muat misi. Saat bermain, + tetap membuka menu jeda. Kode: `lewati_video` di `runtime/pad.inc`;
video ditandai selesai seperti habis sendiri, jadi game memakai jalurnya sendiri.

## Efek

Diukur di menu, video, dan misi pertama: semua fitur GX yang dipakai game sudah ditiru (kabut, cahaya, bayangan, blur, campuran, film, anisotropi).
Fitur yang belum ditiru dicatat di log sebagai `[gx] efek belum ditiru: ...` bila misi lain memakainya. Sengaja tidak ditiru: penghalus vertikal
untuk TV (filter salinan layar). Suara: game tidak memakai filter low-pass; gema hanya dipakai menu HOME. Getar dimatikan atas permintaan.

## Kinerja

- Pengurai GX bekerja sejajar dengan game: penungguan GPU di ujung frame dipindah ke awal penggambaran berikutnya (`gx_tunda_selesai`, `runtime/hooks.inc`).
- Bacaan disc async dikerjakan thread sendiri (`runtime/dvd.inc`); game tidak berhenti menunggu kartu SD.
- Pemecah kendala fisika ditulis langsung di register vektor (`runtime/fisika.inc`); hasilnya sama sampai bit terakhir, uji dengan `-DMW3_UJI_FISIKA`.
- Bobot dan normal pengulit karakter (GQR6/GQR7, 8 bit) dibaca tanpa pemilih format (`mw3_muat8`, `tools/patch_wc.py`).
- Thread game berpindah di ruang pengguna (`runtime/fiber.cpp`), bukan lewat kernel.
- Model yang isinya tetap diperiksa tiap 4 frame (`tak_perlu_periksa`, `runtime/gx_draw.inc`).
- `runtime/shader_awal.bin`: susunan shader misi pertama, disiapkan di awal agar tidak tersendat saat bermain.
- `tools/urutan_panas.txt`: fungsi yang paling sering jalan diletakkan berdampingan saat link.
- Rincian per fungsi di Switch: `profil = true` di `config.ini`.

## Pengaturan

`config.ini` bagian `[video]`: `resolution` (0-3) dan `kilau_senjata`. `kilau_senjata = true` (bawaan) membuat bagian logam senjata tetap mengkilat di
tempat teduh; `false` = seperti versi Wii, hanya mengkilat saat kena matahari. Berkas dari versi lama dilengkapi otomatis. Kode: `pasang_kilau` di `runtime/gx_draw.inc`.

## Cheat

`config.ini` bagian `[cheat]`: `unlimited_ammo = true` menjaga cadangan peluru dan granat tetap penuh; magasin tetap habis dan harus reload.
Bawaannya `false`. Aturan: setiap cheat, termasuk yang ditambahkan nanti, bawaannya mati dan memakai `true`/`false`. Kode: `runtime/curang.inc`.

## Tahap

- [x] 1. Alat ekstrak dan pemeriksa
- [x] 2a. `main.dol` dan `game.rel` masuk, alamat muat modul dihitung, `siapkan.py`
- [x] 2b. workflow `translate` lulus: 18.865 fungsi, 1 dikeluarkan dari optimasi state-free (`mw3-tanpa-statefree.txt`)
- [x] 3a. Runtime dan simulasi: boot, pemuat, modul campaign berjalan
- [x] 3b. Simulasi sampai menu dan masuk misi
- [ ] 4. Kontrol, suara, video: tekstur misi pertama lengkap; suara ada tanpa celah, kualitasnya menunggu didengar
- [x] NRO: `full-build` (manual) lulus
- [ ] 5. Satu misi campaign di simulasi
- [ ] 6. Boot dan ukur di Switch

## Ketepatan pencarian alamat

Diuji dengan acuan Inazuma terhadap alamat yang sudah diketahui: hook 29 dari 32 benar di Basara2, 29 dari 35 di Carbon.
Peta fungsi otomatis menemukan 27.794 dari 27.858 fungsi Carbon, dengan 605 berlebih. Yang bertanda `periksa` atau
`cari-manual` di `alamat-draf.txt` wajib dilihat di disassembly.
