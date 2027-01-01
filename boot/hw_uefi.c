// Maszyna z UEFI i ACPI, np. serwer w chmurze: start z obrazu dysku, tablice stron, zegar i czas.
#include "hw.h"
#include "uefi.h"
u64 offset;
Machine machine;
#define MB2 0x200000UL
__attribute__((aligned(4096))) static u64 memory[512], soos[512], devices[512], bridge[512];

// ---------- przed jądrem ----------
// Ten kawałek działa jeszcze w UEFI, pod adresem, który ono wybrało. Nie może więc czytać wskaźników zapisanych w danych.
extern const u8 _mh_execute_header[];
extern char start_here[] __asm__("_start"), over[] __asm__("_over");
__attribute__((noreturn)) void cross(u64 bridge, u64 tcr_now, u64 over, u64 tcr, u64 table, u64 mair, u64 sctlr, const u64 *go);
typedef u64 (*Efi)(u64, u64, u64, u64, u64);
#define CALL(f, a, b, c, d, e) ((Efi)(f))((u64)(a), (u64)(b), (u64)(c), (u64)(d), (u64)(e))

static u32 at32(u64 p) { u32 v; memcpy(&v, (const void *)p, 4); return v; }
static u64 at64(u64 p) { u64 v; memcpy(&v, (const void *)p, 8); return v; }
static u64 refuse(const u64 *st, const char *why) {
    unsigned short text[200];
    u32 n = 0;
    for (const u8 *s = (const u8 *)why; *s && n < 196; s++) {
        if (*s < 128) text[n++] = *s;
        else { text[n++] = (unsigned short)((s[0] & 31) << 6 | (s[1] & 63)); s++; }
    }
    text[n++] = '\r'; text[n++] = '\n'; text[n] = 0;
    const u64 *out = (const u64 *)st[8], *boot = (const u64 *)st[12];
    CALL(out[1], out, text, 0, 0, 0);
    CALL(boot[31], 10000000, 0, 0, 0, 0);
    return 1UL << 63 | 3;
}
static u64 acpi(u64 xsdt, const char *name) {
    for (u64 p = xsdt + 36; p < xsdt + at32(xsdt + 4); p += 8) if (!memcmp((const void *)at64(p), name, 4)) return at64(p);
    return 0;
}
static u64 unix_time(const u64 *st) {
    u8 t[16];
    memset(t, 0, sizeof t);
    if (CALL(((const u64 *)st[11])[3], t, 0, 0, 0, 0)) return 0;
    i64 y = t[0] | t[1] << 8, m = t[2], zone = (short)(t[12] | t[13] << 8);
    if (m <= 2) { y--; m += 12; }
    i64 days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + t[3] - 1 - 719468;
    return (u64)(days * 86400 + t[4] * 3600 + t[5] * 60 + t[6] + (zone == 2047 ? 0 : zone * 60));
}
// Kontroler przerwań: w MADT jest wspólna część (12) i część tego procesora (w 11 albo w zakresie z 14).
static void read_gic(u64 madt) {
    u64 me, range = 0;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(me));
    me &= 0xff00ffffffUL;
    for (u64 p = madt + 44; p < madt + at32(madt + 4) && ((u8 *)p)[1]; p += ((u8 *)p)[1]) {
        u8 kind = *(u8 *)p;
        if (kind == 12) machine.gicd = at64(p + 8);
        if (kind == 14 && !range) range = at64(p + 4);
        if (kind == 11 && ((u8 *)p)[1] >= 76 && at64(p + 68) == me) machine.gicr = at64(p + 60);
    }
    for (u64 r = range; r && !machine.gicr; ) {
        u64 type = (u64)in(r + 12) << 32 | in(r + 8);
        if ((type >> 32) == ((me >> 32) << 24 | (me & 0xffffff))) machine.gicr = r;
        if (type & 16) break;
        r += type & 2 ? 0x40000 : 0x20000;
    }
}

u64 efi_main(void *image, u64 *st) {
    static u8 map[65536];
    u64 x, *boot = (u64 *)st[12], base = (u64)_mh_execute_header;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(x));
    if (x != 4) return refuse(st, "soos: ta maszyna startuje w trybie, którego soos nie zna (potrzebny EL1)");
    u64 root = 0, acpi_id[2] = { 0x11d3e4f18868e871UL, 0x81883cc7800022bcUL };
    for (u64 i = 0; i < st[13]; i++) if (!memcmp((u8 *)st[14] + 24 * i, acpi_id, 16)) root = at64(st[14] + 24 * i + 16);
    u64 xsdt = root ? at64(root + 24) : 0, madt = xsdt ? acpi(xsdt, "APIC") : 0, mcfg = xsdt ? acpi(xsdt, "MCFG") : 0;
    if (madt) read_gic(madt);
    if (!mcfg || !machine.gicd || !machine.gicr) return refuse(st, "soos: nie ma tablic ACPI z szyną PCI i kontrolerem przerwań GICv3");
    machine.ecam = at64(mcfg + 44);
    machine.first_bus = ((u8 *)mcfg)[54]; machine.last_bus = ((u8 *)mcfg)[55];
    u64 console = acpi(xsdt, "SPCR"), fixed = acpi(xsdt, "FACP");
    if (console && (((u8 *)console)[36] == 3 || ((u8 *)console)[36] == 14)) machine.uart = at64(console + 44);
    machine.smc = fixed && at32(fixed + 4) > 130 && !(((u8 *)fixed)[129] & 2);
    machine.unix_time = unix_time(st);
    __asm__ volatile("isb\nmrs %0, cntvct_el0" : "=r"(machine.ticks));

    u64 at = 0;
    if (CALL(boot[5], 0, 2, (RAM_SIZE + MB2) / 4096, &at, 0)) return refuse(st, "soos: potrzeba 1 GB pamięci");
    u64 to = (at + MB2 - 1) & ~(MB2 - 1), mair, tcr, mmfr, normal = 0;
    for (u64 i = 0; i < RAM_SIZE / 8; i++) { ((u64 *)to)[i] = 0; __asm__ volatile("" : : : "memory"); }
    offset = to - RAM;
    // Adres rzeczy z tego obrazu w jego kopii, czyli tam, gdzie będzie działać jądro.
    #define COPY(x) (to + ((u64)(x) - base))
    u64 payload = base + at64(base + 0x400), size = at64(base + 0x408);
    const Payload *p = (const Payload *)payload;
    if (payload - base > PAYLOAD - RAM || size > PAYLOAD_SIZE) return refuse(st, "soos: obraz jest za duży");
    memory[0] = 0;
    for (u64 i = 0; i < RAM_SIZE / MB2; i++) memory[i] = (to + i * MB2) | NORMAL | NOT_USER | 1;
    for (u64 i = 0; i < 4; i++) soos[i] = (to + SOOS - RAM + i * MB2) | NORMAL | NOT_USER | 1;
    table[1] = COPY(memory) | 3;
    table[4] = COPY(soos) | 3;
    table[8] = COPY(devices) | 3;
    __asm__ volatile("mrs %0, mair_el1\nmrs %1, tcr_el1\nmrs %2, id_aa64mmfr0_el1" : "=r"(mair), "=r"(tcr), "=r"(mmfr));
    while (normal < 8 && (mair >> 8 * normal & 255) != 255) normal++;
    if (!normal || normal > 7) return refuse(st, "soos: nieznane ustawienia pamięci UEFI");
    bridge[0] = (to & ~0x3fffffffUL) | (1UL << 10) | (3UL << 8) | (1UL << 7) | normal << 2 | 1;
    memcpy((void *)to, (const void *)base, payload - base);
    memcpy((void *)(to + PAYLOAD - RAM), p, size);
    memcpy((void *)(to + SOOS - RAM), p + 1, p->soos);
    for (u64 i = to; i < to + PAYLOAD - RAM; i += 64) __asm__ volatile("dc cvau, %0" : : "r"(i));
    for (u64 i = to + SOOS - RAM; i < to + SOOS - RAM + 4 * MB2; i += 64) __asm__ volatile("dc cvau, %0" : : "r"(i));
    __asm__ volatile("dsb ish\nic iallu\ndsb ish\nisb");

    u64 go[3] = { RAM + ((u64)start_here - base), p->main, PAYLOAD + sizeof *p + p->soos };
    u64 wide = (mmfr & 15) < 5 ? mmfr & 15 : 5;
    u64 upper = 25UL << 16 | 1UL << 24 | 1UL << 26 | 3UL << 28 | 2UL << 30;
    u64 next = 25UL | 1UL << 8 | 1UL << 10 | 3UL << 12 | upper | wide << 32, left = 1;
    for (int i = 0; i < 8 && left; i++) {
        u64 n = sizeof map, key, each;
        u32 version;
        if (!CALL(boot[7], &n, map, &key, &each, &version)) left = CALL(boot[29], image, key, 0, 0, 0);
    }
    if (left) return refuse(st, "soos: UEFI nie oddało maszyny");
    cross(COPY(bridge), (tcr & ~0xffbf0000UL) | upper, 0xffffff8000000000UL | (COPY(over) & 0x3fffffff), next, COPY(table), 0xffffffffffffff00UL, 0x30d4181dUL, go);
}

// ---------- jądro ----------
u64 see(u64 physical, u64 size) {
    static u64 used;
    u64 first = physical / MB2, n = (physical + size - 1) / MB2 - first + 1, at = used;
    if (used + n > 512) { put_text("soos: za dużo urządzeń\n"); hw_off(71); }
    for (u64 i = 0; i < n; i++) devices[used++] = (first + i) * MB2 | DEVICE | NOT_USER | NOT_KERNEL | 1;
    __asm__ volatile("dsb ishst\nisb");
    return 0x200000000UL + at * MB2 + physical % MB2;
}
static u64 uart;
void hw_put(u8 c) {
    if (virtio_put(c) || !uart) return;
    for (u32 i = 0; in(uart + 0x18) & 0x20 && i < 1000000; i++) {}
    out(uart, c);
}
int hw_key(void) { return -1; }     // obraz z UEFI to zawsze serwer, a serwer nie ma klawiatury
u32 hw_unix(void) {
    u64 now, f;
    __asm__ volatile("isb\nmrs %0, cntvct_el0\nmrs %1, cntfrq_el0" : "=r"(now), "=r"(f));
    return (u32)(machine.unix_time + (now - machine.ticks) / f);
}
void hw_timer(u64 ticks) {
    u64 which;
    __asm__ volatile("msr cntv_tval_el0, %0\nmsr cntv_ctl_el0, %1\nisb" : : "r"(ticks), "r"(ticks ? 1UL : 0UL));
    if (ticks) return;
    __asm__ volatile("mrs %0, s3_0_c12_c12_0\ndsb sy" : "=r"(which));
    if ((which & 0xffffff) < 1020) __asm__ volatile("msr s3_0_c12_c12_1, %0\nisb" : : "r"(which));
}
void hw_idle(void) {
    u64 f;
    virtio_flush();
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    hw_timer(f / 1000);
    __asm__ volatile("dsb sy\nwfi");
    hw_timer(0);
}
void wait_ms(u64 ms) { u64 end = now_ms() + ms; while (now_ms() < end) {} }
static void firmware(u64 what) {
    register u64 x0 __asm__("x0") = what;
    if (machine.smc) __asm__ volatile("smc #0" : "+r"(x0) : : "x1", "x2", "x3");
    else __asm__ volatile("hvc #0" : "+r"(x0) : : "x1", "x2", "x3");
}
// Serwer, który się zepsuł, startuje od nowa. Przerwa chroni przed kręceniem się w kółko.
__attribute__((noreturn)) void hw_off(int code) {
    put_text("soos: startuję od nowa\n");
    virtio_flush();
    wait_ms(3000);
    firmware(0x84000009UL);
    firmware(0x84000008UL);
    for (;;) __asm__ volatile("wfi");
}

static void start_gic(void) {
    u64 d = see(machine.gicd, 0x10000), r = see(machine.gicr, 0x20000), sgi = r + 0x10000;
    out(d, 0);
    while (in(d) >> 31) {}
    out(d, 1 << 4);
    while (in(d) >> 31) {}
    out(d, 1 << 4 | 1 << 1);
    while (in(d) >> 31) {}
    out(r + 0x14, in(r + 0x14) & ~2u);
    while (in(r + 0x14) & 4) {}
    out(sgi + 0x180, ~0u);
    out(sgi + 0x80, ~0u);
    out(sgi + 0x418, 0x80808080u);
    out(sgi + 0x100, 1u << 27);     // zegar wirtualny, jedyne przerwanie w soos
    __asm__ volatile("msr s3_0_c12_c12_5, %0\nisb\nmsr s3_0_c4_c6_0, %1\nmsr s3_0_c12_c12_4, xzr\nmsr s3_0_c12_c12_7, %2\nisb" : : "r"(7UL), "r"(0xf0UL), "r"(1UL));
}
void hw_start(void) {
    u64 tcr, debug;
    __asm__ volatile("mrs %0, tcr_el1\nmrs %1, id_aa64dfr0_el1" : "=r"(tcr), "=r"(debug));
    // Liczniki procesora, jeśli są, mogłyby zdradzać programom, co robią inne.
    if ((debug >> 8 & 15) % 15) __asm__ volatile("msr pmuserenr_el0, xzr");
    __asm__ volatile("msr tcr_el1, %0\nmsr cntkctl_el1, xzr\nisb\ntlbi vmalle1\ndsb nsh\nisb" : : "r"(tcr | 1UL << 23));
    if (machine.uart) uart = see(machine.uart, 4096);
    start_gic();
    hw_timer(0);
    virtio_start();
}
