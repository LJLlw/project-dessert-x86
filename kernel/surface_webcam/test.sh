#!/bin/sh
# surface-webcam with made-up cameras, on any PC: the Surface (webcam_test.c) and other laptops (find_test.c).
set -eu
cd "$(dirname "$0")"
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
for test in webcam_test find_test; do
  ${CC:-cc} -O2 -g -fsanitize=address,undefined -Wall -Wextra -Werror $test.c -o "$work/$test" -lm
  ASAN_OPTIONS=detect_leaks=0 "$work/$test"
done
