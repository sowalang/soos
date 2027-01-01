#!/bin/sh
# Sprawdza stronę z `./soos web PLIK.html`: sh web/test.sh PLIK.html. Procesor porównuje z procesorem tego Maca, a z gotowej strony uruchamia system.
# Trwa około pół minuty i potrzebuje Node.
set -e
page=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
cd "$(dirname "$0")/.."
W=.sowa/web/test
rm -rf $W
mkdir -p $W
clang -O2 -Wall web/cpu_test.c -o $W/cpu_test
# Instrukcje, których naprawdę używają jądro i programy.
for p in .sowa/boot/kernel .sowa/boot/app .sowa/app_rs .sowa/web/site1/.sowa/app_rs .sowa/web/shop/.sowa/app_rs; do otool -t $p; done | grep -E '^[0-9a-f]{16}' | cut -f2 | tr ' ' '\n' | grep -E '^[0-9a-f]{8}$' | sort -u > $W/words
# run NAZWA POLECENIE...: sprawdzenia idą naraz, a każde pokazuje wynik, gdy się skończy.
run() { n=$1; shift; "$@" > $W/$n.txt 2>&1 || touch $W/failed; cat $W/$n.txt; }
run cpu $W/cpu_test 6 400 "$(date +%s)" < $W/words &
for t in home server fake again; do run $t node web/test.js "$page" $t & done
wait
[ ! -f $W/failed ]
