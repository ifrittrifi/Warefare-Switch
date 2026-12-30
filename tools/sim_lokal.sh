#!/usr/bin/env bash
# Bangun simulasi PC tanpa .NET: sim_lokal.sh <folder WiiCompiled> <Vulkan-Headers/include> <folder kerja>
# WiiCompiled hanya dipakai header runtime-nya.
set -euo pipefail
D=$(cd "$(dirname "$0")/.." && pwd) WC=$1 VK=$2 K=$3
mkdir -p "$K/gen" "$K/obj"
if [ ! -d "$K/wc" ]; then
  mkdir -p "$K/wc"; cp -r "$WC/runtime" "$WC/translator" "$K/wc/"; python3 "$D/tools/patch_wc.py" "$K/wc"
  python3 - "$K/wc/runtime/include/guest_abi/cpu_context.h" <<'PY'
import re, sys
p = sys.argv[1]; s = open(p).read()
s, n = re.subn(r'union PPC_FPR \{.*?\n\};', 'struct PPC_FPR { union { uint64_t raw; double d; struct { float ps1, ps0; } paired; }; double p1; };', s, flags=re.S)
assert n == 1; open(p, "w").write(s)
PY
fi
cat "$D/runtime/curang.inc" "$D/runtime/hooks.inc" > "$K/kait.txt"
python3 "$D/tools/rel.py" "$D/main.dol" "$D/game.rel" 0x8036C000 "$K/gabung.dol" > /dev/null
python3 "$D/tools/terjemah_sim.py" "$K/gabung.dol" "$D/mw3-map.txt" "$K/kait.txt" "$K/baru"
for f in "$K"/baru/*.cpp; do n=$(basename "$f"); cmp -s "$f" "$K/gen/$n" || cp "$f" "$K/gen/$n"; done
for f in "$K"/gen/*.cpp; do [ -f "$K/baru/$(basename "$f")" ] || rm -f "$f" "$K/obj/$(basename "$f" .cpp).o"; done
F="-march=x86-64-v3 -std=gnu++17 -fno-fast-math -ffp-contract=off -fno-strict-aliasing -w -DVK_NO_PROTOTYPES -I$K/wc/runtime/include -I$D/runtime -I$D/sim -I$VK"
{
  printf 'B=%s\nF=%s\n' "$K" "$F"
  echo 'all: $(patsubst $(B)/gen/%.cpp,$(B)/obj/%.o,$(wildcard $(B)/gen/*.cpp)) '"$(for f in "$D"/runtime/{guest,memory,gx,config,gpu,shader_gx,fiber}.cpp "$D"/sim/{host,layar,ppc,profil_sim}.cpp; do echo "$K/obj/rt_$(basename "$f" .cpp).o"; done | xargs)"
  printf '$(B)/obj/%%.o: $(B)/gen/%%.cpp %s/sim/ppc.h\n\tclang++ $(F) -O1 -c $< -o $@\n' "$D"
  for f in "$D"/runtime/{guest,memory,gx,config,gpu,shader_gx,fiber}.cpp "$D"/sim/{host,layar,ppc,profil_sim}.cpp; do
    printf '%s/obj/rt_%s.o: %s %s\n\tclang++ $(F) -O2 -g1 -c $< -o $@\n' "$K" "$(basename "$f" .cpp)" "$f" "$(ls "$D"/runtime/*.inc "$D"/runtime/*.h "$D"/sim/*.h | xargs)"
  done
} > "$K/Makefile"
make -s -j"$(nproc)" -f "$K/Makefile" all
W=$(grep -oE '^(TRACE|SKIP)\([0-9A-F]+|__wrap_func_[0-9A-F]{8}' "$K/kait.txt" | grep -oE '[0-9A-F]{8}$' | sort -u | sed 's/^/-Wl,--wrap=func_/' | xargs)
clang++ -fuse-ld=lld -rdynamic -pthread $W "$K"/obj/*.o -lm -ldl -o "$K/sim"
ls -lh "$K/sim"
