#!/usr/bin/env bash
# Use an official source release containing configure, and an MSYS2 POSIX shell.
set -euo pipefail
if [[ $# != 2 || ( "$1" != x64 && "$1" != arm64 ) ]]; then
    echo "Usage: bash scripts/build-sodium.sh {x64|arm64} /path/to/libsodium-source" >&2
    exit 2
fi
arch=$1
source_dir=$(cd "$2" && pwd)
root=$(cd "$(dirname "$0")/.." && pwd)
if [[ $arch == arm64 ]]; then cpu=aarch64; else cpu=x86_64; fi
triplet="$cpu-w64-mingw32"
: "${LLVM_MINGW_ROOT:?Set LLVM_MINGW_ROOT to your llvm-mingw directory}"
toolchain=$(cygpath -u "$LLVM_MINGW_ROOT")
export PATH="$toolchain/bin:$PATH"
export CC="$triplet-clang" AR=llvm-ar RANLIB=llvm-ranlib NM=llvm-nm
export STRIP=llvm-strip DLLTOOL="$triplet-dlltool" WINDRES="$triplet-windres"
for tool in "$CC" "$AR" "$RANLIB" "$NM" make; do command -v "$tool" >/dev/null; done
[[ -f "$source_dir/configure" ]] || { echo 'Use a release tarball containing configure.' >&2; exit 2; }
mkdir -p "$root/build/sodium-$arch"
cd "$root/build/sodium-$arch"
bash "$source_dir/configure" --host="$triplet" --prefix="$root/third_party/sodium/$arch" \
    --disable-shared --enable-static --disable-dependency-tracking
make -j"${JOBS:-4}"
make install
