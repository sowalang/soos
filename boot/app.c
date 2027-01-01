// Jedyna droga z programu do jądra: pięć wywołań przez instrukcję svc.
#include "library.h"

// Te same adresy ustawia start_app w kernel.c.
u64 heap = 0x120000000UL, heap_start = 0x120000000UL, heap_end = 0x122000000UL, stack_end = 0x130200000UL, stack_size = 0x200000UL;

static u64 call(u64 what, u64 a, u64 b, u64 *second) {
    register u64 x0 __asm__("x0") = a;
    register u64 x1 __asm__("x1") = b;
    register u64 x8 __asm__("x8") = what;
    __asm__ volatile("svc #0" : "+r"(x0), "+r"(x1) : "r"(x8) : "memory");
    if (second) *second = x1;
    return x0;
}
__attribute__((noreturn)) void sys_exit(int code) { for (;;) call(0, (u64)(u32)code, 0, 0); }
void sys_write(int fd, const u8 *b, u64 n) { while (n) { u64 k = n < 1024 ? n : 1024; call(1, (u64)b, k, 0); b += k; n -= k; } }
void sys_time(u64 *ns, u64 *unix_time) { *ns = call(2, 0, 0, unix_time); }
u32 sys_random(void) { return (u32)call(3, 0, 0, 0); }
void sys_sleep(u64 ns) { call(4, ns, 0, 0); }
// Program nie ma klawiatury.
i64 sys_read(void *b, u64 n) { return 0; }

void begin(int (*entry)(int, char **)) {
    argv_[0] = "app"; argc_ = 1;
    sys_exit(entry(argc_, argv_));
}
