// Jedyna droga z programu do jądra: wywołania przez instrukcję svc.
#include "library.h"

// Te same adresy ustawia start_app w kernel.c.
u64 heap = 0x120000000UL, heap_start = 0x120000000UL, heap_end = 0x126000000UL, stack_end = 0x130600000UL, stack_size = 0x600000UL;

// 0 koniec, 1 tekst, 2 czas, 3 losowość, 4 sen, 5 nasłuch, 6 przyjęcie połączenia, 7 odczyt, 8 zapis, 9 zamknięcie, 10 stan połączeń, 11 czekanie na sieć albo na drugi program, 12 następny plik, 13 odczyt z pliku, 14 prawo do ścieżki,
// 15 prawo do serwera, 16 połączenie z serwerem, 17 własne zmienne środowiska, 18 zapis do drugiego programu, 19 odczyt od drugiego programu.
u64 call(u64 what, u64 a, u64 b, u64 c, u64 d, u64 *second) {
    register u64 x0 __asm__("x0") = a;
    register u64 x1 __asm__("x1") = b;
    register u64 x2 __asm__("x2") = c;
    register u64 x3 __asm__("x3") = d;
    register u64 x8 __asm__("x8") = what;
    __asm__ volatile("svc #0" : "+r"(x0), "+r"(x1) : "r"(x2), "r"(x3), "r"(x8) : "memory");
    if (second) *second = x1;
    return x0;
}
__attribute__((noreturn)) void sys_exit(int code) { for (;;) call(0, (u64)(u32)code, 0, 0, 0, 0); }
void sys_write(int fd, const u8 *b, u64 n) { while (n) { u64 k = call(1, (u64)b, n, 0, 0, 0); b += k; n -= k; } }
void sys_time(u64 *ns, u64 *unix_time) { *ns = call(2, 0, 0, 0, 0, unix_time); }
u32 sys_random(void) { return (u32)call(3, 0, 0, 0, 0, 0); }
void sys_sleep(u64 ns) { call(4, ns, 0, 0, 0, 0); }
// Program nie ma klawiatury.
i64 sys_read(void *b, u64 n) { return 0; }

void threads_start(void);
extern int helper;
void begin(int (*entry)(int, char **), u64 is_helper) {
    helper = (int)is_helper;
    argv_[0] = "app"; argc_ = 1;
    threads_start();
    sys_exit(entry(argc_, argv_));
}
