// Urządzenia maszyny z vm.c. UART PL011, zegar PL031 i wyłączanie przez PSCI mają te same adresy co w maszynie `virt` z QEMU. Losowości, skrzynki, TIMER i CARD tam nie ma.
#include "hw.h"
#define UART 0x09000000UL
#define RTC 0x09010000UL
#define ENTROPY 0x09080000UL
#define MAILBOX 0x090A0000UL
#define TIMER 0x090B0000UL
// Karta sieciowa: czy jest, rozmiar ramki, która przyszła, gdzie ją wpisać, skąd i ile bajtów wysłać. vm.c jej nie ma, a web/machine.js tak.
#define CARD 0x090C0000UL
u64 offset;
static int has_net;

void hw_put(u8 c) { while (in(UART + 0x18) & 0x20) {} out(UART, c); }
int hw_key(void) { return in(UART + 0x18) & 0x10 ? -1 : (int)(in(UART) & 255); }
u32 hw_unix(void) { return in(RTC); }
// Gdy tego urządzenia nie ma, procesor zgłasza wyjątek i system staje: udawana losowość byłaby dziurą.
u32 hw_random(void) { return in(ENTROPY); }
void hw_timer(u64 ticks) {
    __asm__ volatile("msr cntv_tval_el0, %0\nmsr cntv_ctl_el0, %1\nisb" : : "r"(ticks), "r"(ticks ? 1UL : 0UL));
    if (ticks) out(TIMER, 1);
}
void hw_idle(void) { __asm__ volatile("wfi"); }
u32 hw_mail(void) { return in(MAILBOX); }
int hw_take_mail(u8 *to) { out(MAILBOX + 8, (u32)(u64)to); return 1; }
// Skrzynka jest poza maszyną, więc paczki nie giną.
int hw_save(const u8 *package, u32 n) { return 1; }
// Ta maszyna nie ma dysku, więc nie ma na niej plików.
u32 hw_data_files(u64 *sectors) { *sectors = 0; return 0; }
int hw_data(u64 at, u8 *to, u32 n) { return 0; }
void hw_poll(void) {
    u32 n;
    while (has_net && (n = in(CARD + 4))) { out(CARD + 8, (u32)BUFFERS); net_frame((u8 *)BUFFERS, n); }
}
void hw_push(void) {}
int hw_send(const u8 *frame, u32 n) {
    if (has_net) { out(CARD + 12, (u32)(u64)frame); out(CARD + 16, n); }
    return has_net;
}

__attribute__((noreturn)) void hw_off(int code) {
    register u64 x0 __asm__("x0") = 0x84000008UL;
    register u64 x1 __asm__("x1") = (u64)code;
    __asm__ volatile("hvc #0" : : "r"(x0), "r"(x1));
    for (;;) __asm__ volatile("wfi");
}

// Każdy wpis to 1 GB pod tym samym adresem. 0 to urządzenia, 1 to pamięć, 4 to soos.
void hw_start(void) {
    table[0] = 0x00000000UL | DEVICE | NOT_USER | NOT_KERNEL | 1;
    table[1] = RAM | NORMAL | NOT_USER | 1;
    table[4] = CODE | NORMAL | NOT_USER | 1;
    u64 mair = 0xff00UL;
    u64 tcr = 25UL | (1UL << 8) | (1UL << 10) | (3UL << 12) | (1UL << 23) | (1UL << 32);
    __asm__ volatile("msr mair_el1, %0\nmsr tcr_el1, %1\nisb" : : "r"(mair), "r"(tcr));
    use_table(table);
    u64 s;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(s));
    s |= (1UL << 0) | (1UL << 2) | (1UL << 12);
    // Program nie może wyłączyć przerwań (9), czyścić pamięci podręcznej (14, 15, 26) ani usypiać procesora (16).
    s &= ~((1UL << 9) | (1UL << 14) | (1UL << 15) | (1UL << 16) | (1UL << 26));
    __asm__ volatile("msr sctlr_el1, %0\nmsr cntkctl_el1, xzr\nisb" : : "r"(s) : "memory");
    static const u8 mac[6] = { 2, 0, 0, 0, 0, 1 };
    has_net = in(CARD) == 1;
    if (has_net) net_start(mac, 1500, (void *)NET);
}
