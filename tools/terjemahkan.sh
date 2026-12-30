#!/usr/bin/env bash
# Jalankan penerjemah dari folder WiiCompiled. Fungsi yang membuatnya berhenti karena optimasi state-free dicatat ke
# daftar pengecualian lalu terjemahan diulang. Kesalahan lain langsung menghentikan.
#   terjemahkan.sh <alamat mulai> <log> <daftar pengecualian>
set -euo pipefail
MULAI=$1 LOG=$2 DAFTAR=$3
export MW3_TANPA_STATEFREE=$DAFTAR DOTNET_DbgEnableMiniDump=0
ulimit -c 0
touch "$DAFTAR"
for i in $(seq 1 60); do
  if dotnet translator/src/Translator.Cli/bin/Release/net8.0/Translator.Cli.dll \
      translate-recursive "$MULAI" --project projects/mw3/mw3.yml > "$LOG" 2>&1; then
    echo "terjemahan selesai pada percobaan $i, $(wc -l < "$DAFTAR") fungsi tanpa state-free:"; cat "$DAFTAR"
    exit 0
  fi
  a=$(grep -oE 'State-free ABI at 0x[0-9A-F]{8}' "$LOG" | head -1 | grep -oE '[0-9A-F]{8}$' || true)
  if [ -z "$a" ] || grep -qx "$a" "$DAFTAR"; then tail -n 60 "$LOG" | cut -c1-600; exit 1; fi
  echo "percobaan $i: $a dikeluarkan dari state-free"
  echo "$a" >> "$DAFTAR"
done
echo "terlalu banyak pengecualian"; exit 1
