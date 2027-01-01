#!/bin/sh
# Buduje do .sowa/boot maszynę wirtualną, jądro i bibliotekę, którą dostaje każdy program. Sowa nie umie uruchamiać innych programów, więc to skrypt.
set -e
cd "$(dirname "$0")/.."
B=.sowa/boot
mkdir -p $B
clang -O2 -Wall -Wno-unused-parameter -framework Hypervisor boot/vm.c -o $B/vm
codesign -s - -f --entitlements boot/vm.entitlements $B/vm 2>/dev/null
C="clang -target arm64-apple-macos15 -O2 -Wall -Wno-unused-parameter -ffreestanding -fno-builtin -fno-stack-protector -mgeneral-regs-only -c"
for f in kernel library app; do $C boot/$f.c -o $B/$f.o; done
clang -target arm64-apple-macos15 -c boot/start.s -o $B/start.o
L="ld -static -arch arm64 -platform_version macos 15 15 -pagezero_size 0"
$L -e _start -image_base 0x40000000 $B/start.o $B/kernel.o $B/library.o -o $B/kernel
$L -e _begin -image_base 0x110000000 $B/app.o $B/library.o -o $B/app
