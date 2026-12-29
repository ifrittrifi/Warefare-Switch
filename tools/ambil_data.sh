#!/usr/bin/env bash
# Dijalankan di Termux. Mengekstrak disc lalu mengemas kode game dan daftar isinya (bukan data gamenya).
#   bash ambil_data.sh [file.rvz]
# Hasil: Warefare-Switch/game (untuk kartu SD) dan Download/MW3-kode.zip (untuk dikirim).
set -euo pipefail
SD=${SD:-/storage/emulated/0}
DISC=${1:-$SD/download/1DMP/Compressed/RVZ/Call of Duty - Modern Warfare 3 (USA).rvz}
GAME=$SD/Warefare-Switch/game
ZIP=$SD/Download/MW3-kode.zip
NOD=$HOME/nodtool-mw3
URL=https://github.com/encounter/nod/releases/download/v2.0.0-alpha.12/nodtool-linux-aarch64
SHA=${NOD_SHA:-33e801c0e4aee7e714ad84e89521f50e2f79005571b9d4779b695e44ea21ff99}
gagal() { echo "GAGAL: $*"; exit 1; }

[ -r "$DISC" ] || gagal "file tidak ada atau izin penyimpanan belum diberikan (termux-setup-storage): $DISC"
[ "$(head -c 3 "$DISC")" = RVZ ] || gagal "bukan file RVZ: $DISC"
for p in curl zip; do command -v $p >/dev/null || pkg install -y $p; done
if ! echo "$SHA  $NOD" | sha256sum -c --status 2>/dev/null; then
  curl -fL -o "$NOD" "$URL"
  echo "$SHA  $NOD" | sha256sum -c --status || gagal "nodtool rusak saat diunduh, jalankan lagi"
fi
chmod +x "$NOD"

rm -rf "$GAME" "$ZIP"      # sisa ekstrak sebelumnya
mkdir -p "$GAME" "$(dirname "$ZIP")"
# RVZ termampatkan: batas atas kebutuhan adalah ukuran ISO asli, tertulis di kepala file (0x24, big endian)
iso=$((16#$(od -An -v -tx1 -j36 -N8 "$DISC" | tr -d ' \n') / 1048576))
sisa=$(($(df -Pk "$GAME" | awk 'NR==2 {print $4}') / 1024))
echo "ukuran ISO asli $iso MB, sisa penyimpanan $sisa MB"
[ "$sisa" -gt "$iso" ] || echo "PERINGATAN: sisa penyimpanan lebih kecil dari ISO asli, ekstrak bisa gagal"
"$NOD" extract -q "$DISC" "$GAME" || gagal "ekstrak berhenti (penyimpanan penuh atau file RVZ rusak)"
[ -s "$GAME/sys/main.dol" ] && [ -s "$GAME/sys/fst.bin" ] || gagal "sys/main.dol atau sys/fst.bin tidak ada"

K=$(mktemp -d); trap 'rm -rf "$K"' EXIT
cp -r "$GAME/sys" "$K/"
cd "$GAME"
# kode tambahan dan peta simbol bila ada di disc
find files -type f \( -iname '*.dol' -o -iname '*.rel' -o -iname '*.rso' -o -iname '*.elf' -o -iname '*.sel' \
  -o -iname '*.map' -o -iname '*.str' -o -iname 'opening.bnr' \) -size -20M | while IFS= read -r f; do
  mkdir -p "$K/$(dirname "$f")"; cp "$f" "$K/$f"
done
# kode di atas 20 MB tidak ikut dikemas: sebutkan supaya tidak hilang diam-diam
find files -type f \( -iname '*.dol' -o -iname '*.rel' -o -iname '*.rso' -o -iname '*.elf' \) -size +19M -exec echo "PERINGATAN, kode besar tidak dikemas:" {} \;
echo "menyusun daftar file..."
# ukuran, 32 byte pertama, nama
find files -type f | sort | while IFS= read -r f; do
  printf '%s %s %s\n' "$(stat -c %s "$f")" "$(head -c 32 "$f" | od -An -v -tx1 | tr -d ' \n')" "$f"
done > "$K/daftar_file.txt"
( cd "$K" && zip -qr "$ZIP" . )
echo; echo "SELESAI: game $(head -c 6 "$GAME/sys/boot.bin"), $(wc -l < "$K/daftar_file.txt") file, $(du -sm "$GAME" | cut -f1) MB"
ls -lh "$ZIP"
