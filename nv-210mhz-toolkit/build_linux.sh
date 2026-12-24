#!/usr/bin/env bash
# Native Linux build & verification script (Linux counterpart to build.ps1).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

echo "=== Toolchain ==="
gcc --version | head -n 1
make --version | head -n 1
python3 --version

if gcc -O2 -Wall -Wextra -Werror -fhardened -Wno-hardened -x c -c /dev/null -o /dev/null 2>/dev/null; then
    HARDEN_FLAGS="-fhardened -Wno-hardened"
else
    HARDEN_FLAGS="-fstack-protector-strong -D_FORTIFY_SOURCE=2 -fPIE"
fi

echo
echo "=== 1. Build & Run Full Linux Test Suite (6 suites) ==="
make -B test HARDEN="$HARDEN_FLAGS"

echo
echo "=== 2. Binary Checksums ==="
sha256sum build/nv-210mhz-fix build/ab-clean-curve build/nv-210mhz-gui

echo
echo "=== 3. Static Analysis (GCC -fanalyzer) ==="
tmp_dir="$(mktemp -d)"
trap 'rm -rf -- "$tmp_dir"' EXIT
gcc -std=c11 -Wall -Wextra -Werror -fanalyzer -O2 \
    -Inv-210mhz-toolkit/src/linux -Inv-210mhz-toolkit/src/core \
    nv-210mhz-toolkit/src/core/sha256.c \
    nv-210mhz-toolkit/src/core/vbios_parse.c \
    nv-210mhz-toolkit/src/core/ada_reloc.c \
    nv-210mhz-toolkit/src/core/vbios_patch.c \
    nv-210mhz-toolkit/src/linux/linux_main.c \
    nv-210mhz-toolkit/src/linux/linux_gpu.c \
    -ldl -o "$tmp_dir/nv-210mhz-analyzer"
gcc -std=c11 -Wall -Wextra -Werror -fanalyzer -O2 \
    -Inv-210mhz-toolkit/src/linux -Inv-210mhz-toolkit/src/core \
    nv-210mhz-toolkit/src/core/sha256.c \
    nv-210mhz-toolkit/src/linux/ab_linux.c \
    -lm -o "$tmp_dir/ab-analyzer"
gcc -std=c11 -Wall -Wextra -Werror -fanalyzer -O2 \
    nv-210mhz-toolkit/src/linux/linux_gui.c \
    -ldl -lpthread -o "$tmp_dir/gui-analyzer"
echo "PASS: GCC -fanalyzer clean for nv-210mhz-fix, ab-clean-curve, and nv-210mhz-gui"

echo
echo "=== ALL LINUX VERIFICATION CHECKS PASSED ==="
