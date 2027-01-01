#!/bin/sh
# Has Terakan compile a shader for each thing Vulkan 1.0 asks of shaders, without the card
# (../nocard). Says which it refuses; nothing is drawn.
#   sh run.sh [the driver's .json]
here=$(cd "$(dirname "$0")" && pwd)
icd=${1:-$here/../../../build/src/amd/terascale/vulkan/terascale_devenv_icd.x86_64.json}
out=$(mktemp -d) || exit 1
cc -o "$out/compile" "$here/compile.c" -I/usr/local/include -L/usr/local/lib -lvulkan || exit 1
ulimit -c 0
cd "$here" || exit 1
for s in *.comp *.frag *.vert; do glslc -O --target-env=vulkan1.0 "$s" -o "$out/$s.spv" || exit 1; done
bad=0 good=0
for s in *.comp *.frag *.vert; do
    case $s in
        std.vert|plain.frag) continue ;;
        *.comp) set -- comp "$out/$s.spv" ;;
        *.vert) set -- gfx "$out/$s.spv" "$out/plain.frag.spv" ;;
        *) set -- gfx "$out/std.vert.spv" "$out/$s.spv" ;;
    esac
    LD_PRELOAD="$here/../nocard/nocard.so" NOCARD_FILE="$out/$s.card" VK_DRIVER_FILES="$icd" VK_ICD_FILENAMES="$icd" \
        "$out/compile" "$@" > "$out/$s.log" 2>&1
    if [ $? = 0 ] && ! grep -qi 'unsupported\|assert' "$out/$s.log"; then good=$((good + 1))
    else bad=$((bad + 1)); echo "BAD  $s: $(grep -i 'unsupported\|assert\|unknown' "$out/$s.log" | head -1)"; fi
done
echo "$good compiled, $bad refused (logs: $out)"
[ $bad = 0 ]
