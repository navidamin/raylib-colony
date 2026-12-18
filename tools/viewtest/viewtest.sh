#!/usr/bin/env bash
# Headless screenshots of the game walk: the level ladder as the game runs it
# (Globe -> District -> Site), then the founded colony's Colony and Sect views.
#   tools/viewtest/viewtest.sh            -> build/viewtest/vt_*.png
#   tools/viewtest/viewtest.sh myprefix
set -euo pipefail
cd "$(dirname "$0")/../.."
PREFIX="${1:-build/viewtest/vt}"
mkdir -p "$(dirname "$PREFIX")"
cmake --build build --target colony_viewtest -j"$(nproc)"
LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe \
    xvfb-run -a ./build/src/colony_viewtest --shots "$PREFIX"
echo "wrote ${PREFIX}_{orbital,district,district_out,site,colony,sect,orbital_two}.png"
