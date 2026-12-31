#!/usr/bin/env bash
# Kompilasi semua fungsi hasil rekompilasi untuk AArch64.
# Pakai: compile_recomp.sh <dir_functions> <dir_include_runtime> <dir_out> <dir_cache>
# INCREMENTAL=1: objek di cache dipakai ulang bila isi sumber + header + flag + compiler sama.
set -euo pipefail
SRC=$1 INC=$2 OUT=$3 CACHE=$4
# Header WiiCompiled butuh Clang (GCC tidak bisa), jadi: clang dengan sysroot devkitA64.
DKA=${DEVKITPRO:-/opt/devkitpro}/devkitA64
if [ -z "${CXX:-}" ]; then
  command -v clang++ >/dev/null || { apt-get update -qq && apt-get install -y -qq clang >/dev/null; }
  CXX=clang++
  inc=""
  while read -r d; do inc="$inc -isystem $d"; done < <("$DKA/bin/aarch64-none-elf-g++" -E -x c++ - -v </dev/null 2>&1 \
    | sed -n '/#include <...> search starts here:/,/End of search list./p' | grep '^ ' | sed 's/^ //' \
    | grep -vE '/gcc/aarch64-none-elf/[0-9.]+/include(-fixed)?$')
  ARCH="--target=aarch64-none-elf --sysroot=$DKA/aarch64-none-elf -mcpu=cortex-a57+crypto -fPIE -ffixed-x28 -ffunction-sections -femulated-tls -D__SWITCH__ -D_GNU_SOURCE $inc"
fi
AR=${AR:-$DKA/bin/aarch64-none-elf-ar}
ARCH=${ARCH:--fPIE}
FLAGS="$ARCH -std=c++20 -O2 -fno-fast-math -ffp-contract=off -fno-strict-aliasing -w -I$INC -I$SRC"
BUDGET=${BUDGET:-19200}
# Profil jalannya game (dari simulasi, misi pertama): compiler merapatkan jalur yang sering dijalankan dan menyingkirkan yang jarang.
# Berkas .profdata dibuat clang 18; clang yang lebih tua tidak bisa membacanya, jadi dirakit ulang dari bentuk teksnya.
# Kalau profil tidak bisa dipakai, build tetap jalan tanpa profil.
SINI=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd); PGO=""
if [ -s "$SINI/profil_cpu.profdata.gz" ] && [ -s "$SINI/urutan_panas.txt" ]; then
  mkdir -p "$OUT/pgo"
  VC=$($CXX -dumpversion | cut -d. -f1)
  if [ "$VC" -ge 18 ]; then gzip -dc "$SINI/profil_cpu.profdata.gz" > "$OUT/pgo/mw3.profdata"
  else
    ALAT=$(command -v "llvm-profdata-$VC" || command -v llvm-profdata || true)
    if [ -z "$ALAT" ]; then apt-get install -y -qq llvm >/dev/null 2>&1 || true; ALAT=$(command -v "llvm-profdata-$VC" || command -v llvm-profdata || true); fi
    gzip -dc "$SINI/profil_cpu.txt.gz" > "$OUT/pgo/mw3.txt"
    [ -z "$ALAT" ] || "$ALAT" merge -sparse "$OUT/pgo/mw3.txt" -o "$OUT/pgo/mw3.profdata" || rm -f "$OUT/pgo/mw3.profdata"
  fi
  if [ -s "$OUT/pgo/mw3.profdata" ]; then
    C=$(while read -r a; do [ -f "$SRC/func_$a.cpp" ] && echo "$SRC/func_$a.cpp" && break; done < "$SINI/urutan_panas.txt" || true)
    if [ -n "$C" ] && $CXX ${FLAGS/ -w / } -fprofile-instr-use="$OUT/pgo/mw3.profdata" -Wprofile-instr-out-of-date -c "$C" -o "$OUT/pgo/uji.o" 2> "$OUT/pgo/uji.log"; then
      PGO="-fprofile-instr-use=$OUT/pgo/mw3.profdata"
    fi
    echo "profil CPU: clang $VC, $([ -n "$PGO" ] && echo dipakai || echo TIDAK dipakai); $(grep -oE 'of [0-9]+ functions, [0-9]+ ha.* data' "$OUT/pgo/uji.log" | head -1)"
  else echo "profil CPU: TIDAK dipakai (clang $VC, profil tidak bisa dirakit)"; fi
  sed 's/^/func_/' "$SINI/urutan_panas.txt" > "$OUT/pgo/panas.txt"
fi
INCREMENTAL=${INCREMENTAL:-0}
mkdir -p "$OUT/obj" "$OUT/log" "$CACHE"
GLOBAL=$( { "$CXX" --version | head -1; echo "$ARCH -O2 -std=c++20"; sha256sum "$0" | cut -d' ' -f1; [ -z "$PGO" ] || sha256sum < "$OUT/pgo/mw3.profdata"
  cd "$INC" && find . -type f -print0 | sort -z | xargs -0 sha256sum; cd "$SRC" && find . -name '*.h' -print0 | sort -z | xargs -0 -r sha256sum; } | sha256sum | cut -d' ' -f1)
# precompiled header: mempercepat ribuan file yang memakai header yang sama
if [ -f "$INC/guest_abi/guest_abi.h" ]; then
  mkdir -p "$OUT/pch"
  printf '#include "guest_abi/guest_abi.h"\n' > "$OUT/pch/mw3_pch.h"
  if $CXX $FLAGS -x c++-header "$OUT/pch/mw3_pch.h" -o "$OUT/pch/mw3.pch" 2> "$OUT/log/pch.log"; then
    FLAGS="$FLAGS -include-pch $OUT/pch/mw3.pch"
  else
    { echo "summary header utama gagal dikompilasi"; head -n 40 "$OUT/log/pch.log"; } | tee "$OUT/report.txt"; exit 1
  fi
fi
export CXX FLAGS OUT CACHE GLOBAL INCREMENTAL PGO
one() {
  f=$1; n=$(basename "$f" .cpp)
  k=$( { echo "$GLOBAL"; cat "$f"; } | sha256sum | cut -d' ' -f1)
  if [ "$INCREMENTAL" = 1 ] && [ -f "$CACHE/$k.o" ]; then cp "$CACHE/$k.o" "$OUT/obj/$n.o"; echo "$n" >> "$OUT/reused.txt"; return 0; fi
  fl=$FLAGS
  # penjadwal: semua bacaan lewat jalur "Slow", tempat loop idle game terdeteksi (runtime/memory.cpp)
  [ "$n" = func_800B5F10 ] && fl="${FLAGS% -include-pch *} -DMW3_LAMBAT"
  pg=""; [ -n "$PGO" ] && grep -qx "$n" "$OUT/pgo/panas.txt" && pg=$PGO
  if { [ -n "$pg" ] && $CXX $fl $pg -c "$f" -o "$OUT/obj/$n.o" 2> /dev/null; } || $CXX $fl -c "$f" -o "$OUT/obj/$n.o" 2> "$OUT/log/$n.log"; then
    cp "$OUT/obj/$n.o" "$CACHE/$k.o"; rm -f "$OUT/log/$n.log"
  else echo "$n" >> "$OUT/failed.txt"; fi
}
export -f one
: > "$OUT/failed.txt"; : > "$OUT/reused.txt"
total=$(find "$SRC" -name '*.cpp' | wc -l)
[ -f "$SRC/jaga_panggilan.cpp" ] || { echo "jalankan tools/susun_panggilan.py dulu"; exit 1; }
[ "$total" -gt 0 ] || { echo "tidak ada file .cpp di $SRC"; exit 1; }
rc=0
find "$SRC" -name '*.cpp' -print0 | sort -z | timeout "$BUDGET" xargs -0 -P"$(nproc)" -I{} bash -c 'one "$1"' _ {} || rc=$?
done_n=$(find "$OUT/obj" -name '*.o' | wc -l); failed=$(wc -l < "$OUT/failed.txt")
{
  echo "summary total=$total ok=$done_n gagal=$failed dari_cache=$(wc -l < "$OUT/reused.txt")"
  [ "$rc" = 124 ] && echo "summary batas waktu habis; jalankan no-cache-build untuk melanjutkan"
  head -n 10 "$OUT/failed.txt" | while read -r n; do echo "===== $n"; grep -m5 -A3 'error' "$OUT/log/$n.log" || head -n 15 "$OUT/log/$n.log"; done
} | tee "$OUT/report.txt"
[ "$done_n" = "$total" ] || exit 1
find "$OUT/obj" -name '*.o' | sort > "$OUT/objects.rsp"
"$AR" rcs "$OUT/libmw3_recomp.a" "@$OUT/objects.rsp"
ls -lh "$OUT/libmw3_recomp.a"
