#!/bin/sh
# Builds Terakan alone (no OpenGL, no other driver) from this tree, as it was
# built for the tries on the iMac. Nothing is installed: the driver and the
# file that tells Vulkan of it stay in the build directory.
#   sh freebsd-x/build.sh [build directory]     (default: ./build)
# Needs: meson ninja pkgconf python3 py-mako py-yaml glslang libdrm zstd, and a C
# and C++ compiler. About 600 steps; a few minutes.
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-$here/build}
meson setup "$out" "$here" \
    -Dbuildtype=release -Db_ndebug=false \
    -Dvulkan-drivers=amd_terascale -Dgallium-drivers= -Dplatforms= \
    -Dglx=disabled -Degl=disabled -Dgles1=disabled -Dgles2=disabled \
    -Dopengl=false -Dgbm=disabled -Dllvm=disabled -Dvideo-codecs= \
    -Dtools= -Dbuild-tests=false -Dzstd=enabled
nice -n 19 ninja -C "$out" -j4
echo
echo "Built. For one program, on a kernel that offers the card's 3D engine:"
echo "  VK_DRIVER_FILES=$out/src/amd/terascale/vulkan/terascale_devenv_icd.x86_64.json <program>"
