#!/bin/sh
# Release build with GCC, without the tests (test.sh runs them). Installs a clean copy into build/release:
#   LICENSE, include/wwiser/*.h, lib/libwwiser.a, lib/cmake/wwiser, bin/wwiser-dump, bin/wwiser-pck
set -e
cd "$(dirname "$0")"
cmake --preset gcc-release
cmake --build --preset gcc-release --target wwiser wwiser-dump wwiser-pck
rm -rf build/release
cmake --install build/gcc-release --prefix build/release --strip
echo "Release: $(pwd)/build/release"
