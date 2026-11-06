#!/bin/sh
# Builds the GCC release with the tests and runs them. Arguments go to ctest:
#   ./test.sh -R package    only the tests with "package" in the name
set -e
cd "$(dirname "$0")"
cmake --preset gcc-release
cmake --build --preset gcc-release
ctest --preset gcc-release "$@"
