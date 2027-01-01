// Typy i to, co procesor z cpu.c dostaje od maszyny: pamięć, zegar i urządzenia.
#pragma once
typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef long long i64;
typedef __UINTPTR_TYPE__ uptr;

#ifndef RAM
#define RAM 0x40000000ull           // tak samo jak w boot/vm.c
#define CODE 0x100000000ull
#endif
#define RAM_SIZE 0x30000000ull
#define CODE_SIZE 0x4000000ull
#define BLOCKS ((RAM_SIZE + CODE_SIZE) >> 21)
#define FREQUENCY 24000000ull       // tyknięcia zegara na sekundę
#ifndef SLICE
#define SLICE 8192                  // co tyle skoków procesor patrzy na zegar
#endif

#define VECTOR(type) type __attribute__((vector_size(16)))
typedef VECTOR(unsigned char) B16; typedef VECTOR(unsigned short) H8; typedef VECTOR(unsigned int) S4; typedef VECTOR(unsigned long long) D2;
typedef VECTOR(signed char) SB16; typedef VECTOR(short) SH8; typedef VECTOR(int) SS4; typedef VECTOR(long long) SD2;
typedef union {
    u8 b[16]; unsigned short h[8]; u32 s[4]; u64 d[2]; float f[4]; double g[2];
    B16 vb; H8 vh; S4 vs; D2 vd; SB16 ib; SH8 ih; SS4 is; SD2 id;
} V;

static u64 now(void);               // w tyknięciach
static u8 *new_block(u32 k);        // 2 MB zer
static u32 device_read(u32 at);
static void device_write(u32 at, u32 v);
