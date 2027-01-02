#!/bin/sh
# Buduje do .sowa/boot maszynę wirtualną, jądro i bibliotekę, którą dostaje każdy program. Sowa nie umie uruchamiać innych programów, więc to skrypt.
set -e
cd "$(dirname "$0")/.."
B=.sowa/boot
mkdir -p $B
clang -O2 -Wall -Wno-unused-parameter -framework Hypervisor boot/vm.c -o $B/vm
codesign -s - -f --entitlements boot/vm.entitlements $B/vm 2>/dev/null
clang -O2 -fobjc-arc -Wall -framework Virtualization -framework Foundation boot/machine.m -o $B/machine
codesign -s - -f --entitlements boot/machine.entitlements $B/machine 2>/dev/null
# Neoverse N1 to najstarszy z popularnych procesorów ARM w chmurach.
C="clang -target arm64-apple-macos15 -mcpu=neoverse-n1 -O2 -Wall -Wno-unused-parameter -ffreestanding -fno-builtin -fno-stack-protector -mgeneral-regs-only -c"
for f in kernel data library app files sqlite net hw_vm hw_uefi virtio server tls unwind; do $C boot/$f.c -o $B/$f.o; done
for f in start app uefi; do clang -target arm64-apple-macos15 -c boot/$f.s -o $B/${f}_s.o; done
L="ld -static -arch arm64 -platform_version macos 15 15 -pagezero_size 0"
$L -e _start -image_base 0x40000000 $B/start_s.o $B/kernel.o $B/data.o $B/hw_vm.o $B/net.o $B/library.o -o $B/kernel
# W pierwszych 4 KB tools/pack wpisuje nagłówek programu UEFI.
$L -e _efi_main -headerpad 0x1000 -image_base 0x40000000 $B/uefi_s.o $B/start_s.o $B/kernel.o $B/data.o $B/hw_uefi.o $B/virtio.o $B/net.o $B/library.o -o $B/kernel_uefi
$L -e _begin -image_base 0x110000000 $B/app.o $B/app_s.o $B/server.o $B/tls.o $B/files.o $B/sqlite.o $B/unwind.o $B/library.o -o $B/app
