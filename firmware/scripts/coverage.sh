#!/bin/sh
# Line coverage of lib/ by the unit tests (needs gcc/gcov). Run from firmware/. Prints one line per source file.
set -eu
rm -rf .pio/build/native
PLATFORMIO_BUILD_FLAGS="--coverage -O0 -lgcov" pio test -e native >/dev/null
find .pio/build/native -name '*.gcda' -path '*/lib[0-9a-f]*/*' ! -path '*Unity*' | while read -r f; do
  gcov -n -o "$(dirname "$f")" "$f" 2>/dev/null | grep -A1 "^File 'lib/.*\.cpp'" | head -2
done | paste - - | sed -E "s/File 'lib\/([^']*)'.*Lines executed:([0-9.]+)% of ([0-9]+)/\2% of \3 lines  \1/" | sort -n
rm -rf .pio/build/native  # the next normal test run builds without coverage again
