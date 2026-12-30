#!/usr/bin/env python3
"""Kemas potongan data game yang dibutuhkan simulasi. Dijalankan di Termux.
  python kemas_data.py [folder ekstrak] [daftar.txt]
Hasil: Download/MW3-data<tahap>-<nomor>.zip, masing-masing di bawah 25 MB. File aslinya tidak diubah.
daftar.txt (untuk tahap berikutnya): "tahap N" lalu "path awal panjang" per baris; panjang 0 = sampai habis."""
import os, sys, zipfile
MB = 1 << 20
BATAS = 24 * MB
TAHAP = "2"   # potongan yang diminta game selama misi pertama, hasil catatan simulasi
DAFTAR = """
sound.pak 17274880 262144
sound.pak 91281184 262144
sound.pak 152403168 262144
sound.pak 183079360 262144
sound.pak 204265504 262144
sound.pak 240710304 262144
sound.pak 271952960 262144
sound.pak 284523712 262144
sound.pak 286214336 262144
sound.pak 293352896 262144
sound.pak 379629568 262144
sound.pak 392840160 262144
sound.pak 492316512 262144
sound.pak 495922464 262144
sound.pak 509312256 262144
sound.pak 551878880 262144
sound.pak 559384512 283072
sound.pak 577882848 262144
sound.pak 580137952 262144
sound.pak 597903552 262144
sound.pak 612456544 262144
sound.pak 626527168 262144
sound.pak 806075520 262144
sound.pak 821628704 262144
sound.pak 822994624 262144
sound.pak 832299456 262144
sound.pak 837554240 262144
sound.pak 860998624 262144
sound.pak 870418432 262144
sound.pak 899945536 262144
sound.pak 915742752 262144
sound.pak 925390336 262144
sound.pak 934842240 262144
sound.pak 974210816 360448
sound.pak 1026292928 262144
sound.pak 1042523264 262144
sound.pak 1087669408 262144
sound.pak 1105920640 262144
highmip.pak 6176 135296
highmip.pak 347680 112352
highmip.pak 556480 51008
highmip.pak 683616 3520
highmip.pak 818144 6016
highmip.pak 834560 299840
highmip.pak 1644448 207776
highmip.pak 2030944 2752
highmip.pak 2048000 63008
highmip.pak 2377536 8576
highmip.pak 2508000 17728
highmip.pak 2691328 148256
highmip.pak 2849696 224
highmip.pak 2960704 3744
highmip.pak 2970912 55296
highmip.pak 3218784 203360
highmip.pak 3484096 15168
highmip.pak 3614336 192
highmip.pak 3619328 99200
highmip.pak 3919520 13856
highmip.pak 4308768 1472
highmip.pak 4683040 1632
highmip.pak 4807808 5472
highmip.pak 5326400 5440
highmip.pak 5627072 117280
highmip.pak 6058592 34496
highmip.pak 6195072 3456
highmip.pak 6574336 2848
highmip.pak 6642720 9184
highmip.pak 7081472 9984
highmip.pak 7423488 101792
highmip.pak 7638688 3296
highmip.pak 7842720 3328
highmip.pak 8115488 1952
highmip.pak 8302368 144480
highmip.pak 8517184 2368
highmip.pak 8574144 8768
highmip.pak 9038304 36416
highmip.pak 9375872 15200
highmip.pak 9436960 92736
highmip.pak 9559008 12000
highmip.pak 9635968 6208
highmip.pak 9851232 10624
highmip.pak 9885344 640
highmip.pak 10002368 244256
highmip.pak 10305568 8320
highmip.pak 10334560 5856
highmip.pak 10367712 8672
highmip.pak 10583584 43904
highmip.pak 11085056 8544
highmip.pak 11472032 43904
highmip.pak 11553184 768
highmip.pak 11659584 10528
highmip.pak 11863776 13056
highmip.pak 12307456 43904
highmip.pak 12654240 79520
highmip.pak 12818048 3936
highmip.pak 13058976 127488
highmip.pak 13304768 2560
highmip.pak 13317952 175808
highmip.pak 13698208 1440
highmip.pak 13714208 82656
highmip.pak 14191072 3904
highmip.pak 14247296 43904
highmip.pak 14489888 5376
highmip.pak 14746688 8064
highmip.pak 15118400 53024
highmip.pak 15256352 3904
highmip.pak 15292864 1728
highmip.pak 15943008 480
highmip.pak 15975648 8288
highmip.pak 15989472 8032
highmip.pak 16086688 122048
highmip.pak 16354464 25696
highmip.pak 16467744 3168
highmip.pak 16495264 65312
highmip.pak 16594176 28768
highmip.pak 16760512 54144
highmip.pak 17037600 63072
highmip.pak 17437568 2272
highmip.pak 17536768 426272
highmip.pak 17999264 216352
highmip.pak 18414688 7648
highmip.pak 18438688 227968
highmip.pak 18744448 47616
highmip.pak 19443520 7712
highmip.pak 19626976 4128
highmip.pak 19637280 2400
highmip.pak 19952000 290432
highmip.pak 20285504 87616
highmip.pak 20737216 8864
highmip.pak 20795808 8032
highmip.pak 20837376 18944
highmip.pak 21005376 5472
highmip.pak 21166176 9728
highmip.pak 21199968 5056
highmip.pak 21424128 176512
highmip.pak 21783840 148256
highmip.pak 22532800 43904
highmip.pak 22650912 8352
highmip.pak 22708416 87616
highmip.pak 22825920 106336
highmip.pak 23442304 156704
highmip.pak 23609792 87616
highmip.pak 24158464 43904
highmip.pak 24860608 43904
highmip.pak 26645824 87616
highmip.pak 28732352 43904
highmip.pak 30400448 43904
highmip.pak 31690560 43904
highmip.pak 44979456 43904
highmip.pak 45815424 43904
highmip.pak 48943840 87616
highmip.pak 54340736 43904
highmip.pak 55042880 87616
highmip.pak 57159200 87616
highmip.pak 58628704 43904
highmip.pak 59423904 43904
highmip.pak 64362624 43904
highmip.pak 64812544 43904
highmip.pak 66437632 43904
highmip.pak 68020608 87808
highmip.pak 68469696 43904
highmip.pak 72821120 43904
highmip.pak 73040448 43904
highmip.pak 82386592 87616
highmip.pak 84155040 43904
highmip.pak 85638240 87616
highmip.pak 86126880 43904
highmip.pak 87231328 43904
highmip.pak 88108640 43904
highmip.pak 94968608 87616
highmip.pak 97362592 87616
highmip.pak 98198112 43904
highmip.pak 98417632 131200
highmip.pak 98686752 43904
highmip.pak 102914912 87616
highmip.pak 106763520 114688
highmip.pak 108963968 87616
highmip.pak 112381344 43904
highmip.pak 114718624 43904
highmip.pak 116857760 131200
highmip.pak 118786944 43904
highmip.pak 121383968 43904
highmip.pak 121611616 43904
highmip.pak 123380256 43904
highmip.pak 124967008 87616
highmip.pak 125317728 43904
highmip.pak 129482720 43968
highmip.pak 130622944 43904
highmip.pak 132963072 43904
highmip.pak 134854592 43968
highmip.pak 139726080 43904
highmip.pak 142473792 43904
highmip.pak 148787744 87616
highmip.pak 151403616 87616
highmip.pak 156925664 87616
highmip.pak 157813152 87616
highmip.pak 160409056 87616
highmip.pak 164642912 43904
highmip.pak 171096992 43904
highmip.pak 176139872 43904
highmip.pak 180876896 43904
highmip.pak 182193184 43904
highmip.pak 183079360 2752
highmip.pak 183934368 43904
highmip.pak 188570336 43904
highmip.pak 189605984 43904
highmip.pak 190168960 43904
highmip.pak 191514752 87616
highmip.pak 193011712 43904
highmip.pak 196079008 43904
highmip.pak 200195360 43904
highmip.pak 205347872 43904
highmip.pak 207652448 43904
highmip.pak 208093664 43904
highmip.pak 208357152 87616
highmip.pak 211585280 43968
highmip.pak 217354432 43904
highmip.pak 221690496 43904
highmip.pak 225037920 43904
highmip.pak 228347488 43968
highmip.pak 229242144 43904
highmip.pak 230670272 672
highmip.pak 233800032 43904
highmip.pak 234940384 43904
highmip.pak 237126208 43904
highmip.pak 238360896 87616
highmip.pak 244730624 87616
highmip.pak 245700160 43904
highmip.pak 245979264 65664
highmip.pak 246752192 43904
highmip.pak 247390976 1120
highmip.pak 248046752 43904
highmip.pak 248968224 43904
highmip.pak 252210688 43904
highmip.pak 252918464 43904
highmip.pak 256265920 43968
highmip.pak 258383616 131200
highmip.pak 260831104 65984
highmip.pak 265816864 87616
voice.pak 2979264 32928
voice.pak 3932608 32928
voice.pak 4457984 32928
voice.pak 9920224 32928
voice.pak 11132416 32928
voice.pak 11252064 32928
voice.pak 23731584 32928
voice.pak 27074208 32928
voice.pak 27801920 32928
voice.pak 30525408 32928
voice.pak 35879328 32928
voice.pak 36974912 32928
voice.pak 47426688 32928
voice.pak 48826400 32928
voice.pak 48919104 57664
voice.pak 50375680 32928
voice.pak 50820160 32928
voice.pak 55400992 32928
voice.pak 60366720 32928
voice.pak 63393664 32928
voice.pak 71336032 32928
voice.pak 72243424 32928
voice.pak 72599968 32928
voice.pak 87692992 32928
voice.pak 92452768 32928
voice.pak 93395168 32928
voice.pak 99163552 32928
voice.pak 99709760 32928
voice.pak 103764896 32928
voice.pak 106313472 32928
voice.pak 110484064 32928
voice.pak 114500352 32928
voice.pak 115014944 32928
voice.pak 116610944 58848
voice.pak 117889088 32928
voice.pak 118228448 32928
voice.pak 119811392 32928
voice.pak 122959904 32928
voice.pak 123273376 32928
voice.pak 129869568 32928
voice.pak 130556864 32928
voice.pak 131187264 32928
voice.pak 138452416 32928
voice.pak 141780352 32928
voice.pak 145602784 32928
voice.pak 153426112 32928
voice.pak 157774816 32928
voice.pak 163989472 32928
voice.pak 164959680 32928
voice.pak 168658560 32928
voice.pak 172865792 32928
voice.pak 176761920 32928
voice.pak 179408224 32928
voice.pak 180207616 32928
voice.pak 183131040 32928
voice.pak 183761632 32928
voice.pak 184846752 32928
voice.pak 187849856 32928
voice.pak 191491712 32928
voice.pak 194875520 32928
voice.pak 195640480 32928
voice.pak 197218528 32928
voice.pak 197569056 32928
voice.pak 198644288 32928
voice.pak 203633376 32928
voice.pak 207205120 32928
voice.pak 211393760 32928
voice.pak 211504096 32928
voice.pak 213089728 32928
voice.pak 214217600 32928
voice.pak 218736800 32928
voice.pak 221559840 32928
voice.pak 221620256 32928
voice.pak 221697856 32928
voice.pak 226618720 32928
voice.pak 230279008 32928
voice.pak 230473632 32928
voice.pak 230602624 32928
voice.pak 230670272 32928
voice.pak 231537408 32928
voice.pak 244204992 32928
voice.pak 245979264 32928
voice.pak 247390976 32928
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
