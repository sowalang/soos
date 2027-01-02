#!/bin/sh
# Sprawdza na Macu sieć, przydział pamięci, prawa do plików, czytanie bazy i rozmowę z programem od TLS losowymi danymi. Trwa kilkanaście sekund.
set -e
cd "$(dirname "$0")/.."
B=.sowa/boot
mkdir -p $B
W="-g -O1 -fno-sanitize-recover=all -Wall -Wno-unused-parameter -Wno-incompatible-library-redeclaration"
(clang $W -fsanitize=address,undefined boot/net.c boot/net_fuzz.c -o $B/net_fuzz && $B/net_fuzz ${1:-1000000}) &
net=$!
(clang $W -fsanitize=address,undefined boot/sqlite_fuzz.c -lsqlite3 -o $B/sqlite_fuzz && $B/sqlite_fuzz $B/fuzz.db) &
sqlite=$!
(clang $W -fsanitize=address,undefined boot/data_fuzz.c -o $B/data_fuzz && $B/data_fuzz) &
data=$!
(clang $W -fsanitize=address,undefined boot/tls_fuzz.c -o $B/tls_fuzz && $B/tls_fuzz) &
tls=$!
clang $W -fsanitize=undefined -fno-builtin boot/memory_fuzz.c -o $B/memory_fuzz && $B/memory_fuzz
wait $net
wait $sqlite
wait $data
wait $tls
