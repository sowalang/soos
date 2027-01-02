// Tyle jądro wie o sprzęcie. hw_vm.c to mała maszyna z vm.c, a hw_uefi.c i virtio.c to maszyna w chmurze.
#pragma once
#include "net.h"
extern u64 offset;              // adres fizyczny minus adres w jądrze
extern u64 table[512];          // tablica stron jądra, każdy wpis to 1 GB

void hw_put(u8 c);              // konsola
int hw_key(void);               // -1: nikt nic nie wpisał
u32 hw_unix(void);
void hw_timer(u64 ticks);       // za tyle taktów przerwie program; 0 wyłącza
void hw_idle(void);             // śpi, najwyżej chwilę
void hw_poll(void);             // pakiety, które przyszły
void hw_push(void);             // pakiety do wysłania
u32 hw_mail(void);              // rozmiar następnej paczki albo 0
int hw_take_mail(u8 *to);       // 0: nie udało się jej przeczytać
int hw_save(const u8 *package, u32 n);   // 0: nie ma dysku, -1: nie udało się zapisać
u32 hw_data_files(u64 *sectors);        // ile plików ma obraz dysku i ile sektorów zajmują razem ze swoją listą
int hw_data(u64 at, u8 *to, u32 n);     // czyta z tej części dysku całe sektory; 0: nie udało się
__attribute__((noreturn)) void hw_off(int code);

__attribute__((noreturn)) void kmain(int (*entry)(int, char **), char *key);
void put_text(const char *s);
void put_hex(u64 x);
u64 clock_ns(void);
void use_table(const u64 *t);

// Pamięć jądra: 768 MB od RAM. Jądro, paczka, zlecenie od soos, bufory urządzeń, pliki z dysku, soos, sterta soos, połączenia, programy, stos soos.
#define RAM 0x40000000UL
#define RAM_SIZE 0x30000000UL
#define MAIL ((u8 *)(RAM + 0x01000000UL))
#define MAIL_SIZE 0x01000000u
#define ORDER ((u8 *)(RAM + 0x02000000UL))
#define ORDER_SIZE 0x01400000UL
#define BUFFERS (RAM + 0x03400000UL)
#define BUFFERS_SIZE 0x00280000UL
#define CACHE ((u8 *)(RAM + 0x03680000UL))
#define CACHE_SIZE 0x00080000u
#define FILES ((File *)(RAM + 0x03700000UL))     // 1 MB
#define SOOS (RAM + 0x03800000UL)
#define HEAP (RAM + 0x04000000UL)
#define PIPES ((u8 *)(RAM + 0x0E7C0000UL))       // 4 razy po 64 KB, koniec sterty soos
#define PIPE_SIZE 0x00010000u
#define NET (RAM + 0x0E800000UL)
#define SLOTS (RAM + 0x10000000UL)
#define SLOT_SIZE 0x07200000UL
#define STACK 0x03800000UL
#define CODE 0x100000000UL      // tu jest kod programu, a dla jądra kod soos

#define NORMAL ((1UL << 10) | (3UL << 8) | (1UL << 2))
#define DEVICE (1UL << 10)
#define NOT_USER (1UL << 54)    // program nie wykona tego kodu
#define NOT_KERNEL (1UL << 53)  // jądro nie wykona tego kodu

static inline u32 in(u64 a) { u32 v; __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(a)); return v; }
static inline void out(u64 a, u32 v) { __asm__ volatile("str %w0, [%1]" : : "r"(v), "r"(a)); }
