#!/bin/sh
# Sprawdza na Macu sieć i przydział pamięci losowymi danymi. Trwa kilkanaście sekund.
set -e
cd "$(dirname "$0")/.."
B=.sowa/boot
mkdir -p $B
W="-g -O1 -fno-sanitize-recover=all -Wall -Wno-unused-parameter -Wno-incompatible-library-redeclaration"
(clang $W -fsanitize=address,undefined boot/net.c boot/net_fuzz.c -o $B/net_fuzz && $B/net_fuzz ${1:-1000000}) &
net=$!
clang $W -fsanitize=undefined -fno-builtin boot/memory_fuzz.c -o $B/memory_fuzz && $B/memory_fuzz
wait $net
