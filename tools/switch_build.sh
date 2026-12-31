#!/usr/bin/env bash
# Dijalankan di image devkitpro/devkita64.
#   switch_build.sh runtime   : kompilasi runtime + MesaBO2 (cepat, dijalankan lebih dulu)
#   switch_build.sh link      : gabungkan dengan libmw3_recomp.a menjadi Warefare-Switch.nro
# OUT/romfs/main.dol = main.dol di repo ini.
# Lingkungan: MINE (repo ini), WC (WiiCompiled), MB (MesaBO2-Switch), MESA_SDK, OUT
set -euo pipefail
: "${MINE:?}" "${WC:?}" "${MB:?}" "${MESA_SDK:?}" "${OUT:?}"
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
DKA=$DEVKITPRO/devkitA64
GCC=$DKA/bin/aarch64-none-elf-gcc
GXX=$DKA/bin/aarch64-none-elf-g++
NM=$DKA/bin/aarch64-none-elf-nm
AR=$DKA/bin/aarch64-none-elf-ar
OBJCOPY=$DKA/bin/aarch64-none-elf-objcopy
O=$OUT/rt
mkdir -p "$O"
ARCH="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -D__SWITCH__"
HOSTINC="-I$MINE/runtime -I$MB/include -I$MESA_SDK/include -I$DEVKITPRO/libnx/include"

case "${1:?runtime|link}" in
runtime)
  VERSI=${GITHUB_SHA:-lokal}; VERSI=${VERSI:0:7}
  dkp-pacman -S --needed --noconfirm switch-zlib switch-libexpat >/dev/null
  command -v clang++ >/dev/null || { apt-get update -qq && apt-get install -y -qq clang >/dev/null; }
  inc=""
  while read -r d; do inc="$inc -isystem $d"; done < <("$GXX" -E -x c++ - -v </dev/null 2>&1 \
    | sed -n '/#include <...> search starts here:/,/End of search list./p' | grep '^ ' | sed 's/^ //' \
    | grep -vE '/gcc/aarch64-none-elf/[0-9.]+/include(-fixed)?$')
  CLANG="clang++ --target=aarch64-none-elf --sysroot=$DKA/aarch64-none-elf -mcpu=cortex-a57+crypto -fPIE -ffixed-x28 -ffunction-sections -femulated-tls -D__SWITCH__ -D_GNU_SOURCE $inc -std=gnu++17 -O1 -fno-fast-math -ffp-contract=off -fno-strict-aliasing -w -I$WC/runtime/include -I$MINE/runtime"
  for f in "$MINE/runtime/guest.cpp" "$MINE/runtime/memory.cpp" "$WC/runtime/src/ppc_helpers.cpp" \
           "$WC/runtime/src/ppc_quantized.cpp" "$WC/runtime/src/fpu_helpers.cpp"; do
    # semuanya jalur panas: akses memori, pencampur suara, matematika paired-single
    echo "clang $(basename "$f")"; $CLANG -O3 -c "$f" -o "$O/$(basename "$f" .cpp).o"
  done
  for f in "$MINE/runtime/main.cpp" "$MINE/runtime/gx.cpp" "$MINE/runtime/gpu.cpp" "$MINE/runtime/shader_gx.cpp" "$MINE/runtime/config.cpp" "$MINE/runtime/fiber.cpp" "$MB/src/mesabo2.cpp"; do
    echo "g++ $(basename "$f")"; $GXX $ARCH $HOSTINC -std=gnu++17 -O3 -DVK_NO_PROTOTYPES -DMW3_VERSI="$VERSI" -c "$f" -o "$O/$(basename "$f" .cpp).o"
  done
  for f in "$MINE/runtime/emutls.c" "$MB/src/elf_stubs.c"; do
    echo "gcc $(basename "$f")"; $GCC $ARCH $HOSTINC -O2 -c "$f" -o "$O/$(basename "$f" .c).o"
  done
  echo "$CLANG" > "$O/clang.cmd"
  ;;
link)
  LIB=$OUT/libmw3_recomp.a
  # tabel semua fungsi untuk panggilan tidak langsung
  "$NM" --defined-only "$LIB" | awk '$2=="T" && $3 ~ /^func_[0-9A-F]+$/ && length($3)==13 {print substr($3,6)}' | sort -u > "$O/funcs.txt"
  {
    echo '#include <stdint.h>'
    echo 'struct CpuContext; struct RegEntry { uint32_t address; void (*fn)(CpuContext *); };'
    sed 's/.*/extern "C" void func_&(CpuContext *);/' "$O/funcs.txt"
    "$NM" --defined-only "$LIB" | awk '$2=="T" && $3 ~ /^jaga_[0-9A-F]+$/ {print "extern \"C\" void " $3 "(CpuContext *);"}'
    echo 'extern const RegEntry g_regTable[]; const RegEntry g_regTable[] = {'
    # fungsi yang register pecahannya perlu dijaga dipanggil lewat pembungkusnya (tools/susun_panggilan.py)
    "$NM" --defined-only "$LIB" | awk '$2=="T" && $3 ~ /^jaga_[0-9A-F]+$/ {print substr($3,6)}' | sort -u > "$O/jaga.txt"
    awk 'NR==FNR {j[$1]=1; next} {print "{0x" $1 "u, " ($1 in j ? "jaga_" : "func_") $1 "},"}' "$O/jaga.txt" "$O/funcs.txt"
    echo '};'
    echo "extern const uint32_t g_regCount; const uint32_t g_regCount = $(wc -l < "$O/funcs.txt");"
  } > "$O/reg_table.cpp"
  $GXX $ARCH -std=gnu++17 -O1 -c "$O/reg_table.cpp" -o "$O/reg_table.o"
  WRAP=""
  # hook di dalam #ifndef __SWITCH__ hanya untuk simulasi: pembungkusnya tidak dikompilasi di sini (sama dengan tools/daftar_hook.py)
  awk '/^[ \t]*#[ \t]*if/ {n++; mati[n] = mati[n-1] || /ifndef[ \t]+__SWITCH__/; next}
       /^[ \t]*#[ \t]*endif/ {n--; next}  !mati[n]' "$MINE/runtime/curang.inc" "$MINE/runtime/hooks.inc" > "$O/hook_switch.txt"
  for a in $(grep -oE '^(TRACE|SKIP)\([0-9A-F]+|__wrap_func_[0-9A-F]{8}' "$O/hook_switch.txt" | grep -oE '[0-9A-F]{8}$' | sort -u); do
    grep -qx "$a" "$O/funcs.txt" || { echo "hook menunjuk fungsi yang tidak ada: $a"; exit 1; }
    WRAP="$WRAP -Wl,--wrap=func_$a"
  done
  # fungsi yang paling sering dijalankan (tools/urutan_panas.txt, dari profil simulasi) diletakkan berdampingan di awal: cache kode
  # dan TLB CPU Switch kecil, sedangkan kode game tersebar di puluhan MB
  rm -rf "$O/panas"; mkdir -p "$O/panas"
  "$AR" t "$LIB" | sort > "$O/isi_lib.txt"
  sed 's/.*/func_&.o/' "$MINE/tools/urutan_panas.txt" | grep -Fxf "$O/isi_lib.txt" > "$O/panas.txt" || true
  (cd "$O/panas" && xargs -r "$AR" x "$LIB") < "$O/panas.txt"
  PANAS=$(sed "s|^|$O/panas/|" "$O/panas.txt")
  echo "fungsi panas didekatkan: $(wc -l < "$O/panas.txt")"
  CHAIN="$MESA_SDK/lib/libvulkan.a $DEVKITPRO/portlibs/switch/lib/libexpat.a $MESA_SDK/lib/libzstd.a $DEVKITPRO/portlibs/switch/lib/libz.a $DEVKITPRO/libnx/lib/libnx.a"
  $GXX -specs=$DEVKITPRO/libnx/switch.specs $ARCH -pthread -Wl,-z,notext -Wl,-u,vkGetInstanceProcAddr $WRAP \
    $PANAS "$O"/*.o "$LIB" $CHAIN $CHAIN -lstdc++ -lm -o "$OUT/Warefare-Switch.elf"
  "$DEVKITPRO/tools/bin/nacptool" --create "Call of Duty: Modern Warfare 3" ifrittrifi 0.0.1 "$OUT/Warefare-Switch.nacp"
  if [ -f "$MINE/runtime/shader_awal.bin" ]; then cp "$MINE/runtime/shader_awal.bin" "$OUT/romfs/"; fi   # shader yang sudah dikenal
  ICON="$MINE/icon.jpg"; [ -f "$ICON" ] || ICON="$DEVKITPRO/libnx/default_icon.jpg"   # JPEG 256x256
  "$DEVKITPRO/tools/bin/elf2nro" "$OUT/Warefare-Switch.elf" "$OUT/Warefare-Switch.nro" --nacp="$OUT/Warefare-Switch.nacp" --icon="$ICON" --romfsdir="$OUT/romfs"
  "$NM" -n -C --defined-only "$OUT/Warefare-Switch.elf" | gzip > "$OUT/Warefare-Switch.map.gz"
  ls -lh "$OUT/Warefare-Switch.nro"
  ;;
esac
