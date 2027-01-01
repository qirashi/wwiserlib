#!/bin/sh
set -eu
cd "$(dirname "$0")"
if [ "$#" -gt 1 ]; then
    echo "Usage: sh build.sh [release|debug|package]" >&2
    exit 1
fi
exec cmake -Dtarget=linux-gcc "-Dmode=${1:-release}" -P cmake/build.cmake
