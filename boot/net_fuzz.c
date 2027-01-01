// Sprawdza boot/net.c na Macu: udaje klienta, gubi i psuje pakiety, a AddressSanitizer pilnuje pamięci. Uruchamia to boot/test.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define memcpy memcpy
#include "net.h"

static u64 clock_now = 100000, sent, seed = 88172645463325252UL;
static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (u32)(seed >> 16); }
u32 hw_random(void) { return rnd(); }
u64 now_ms(void) { return clock_now; }
void net_event(int o) { (void)o; }
static u32 address;
void net_address(u32 ip) { address = ip; }
static u8 wire[64][1514];
static u32 wire_n[64], wire_count;
int hw_send(const u8 *f, u32 n) {
    if (n < 14 || n > 1514) abort();
    sent++;
    if (wire_count < 64) { memcpy(wire[wire_count], f, n); wire_n[wire_count++] = n; }
    return rnd() % 50 != 0;
}
static u32 g16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
static u32 g32(const u8 *p) { return g16(p) << 16 | g16(p + 2); }
static void p16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void p32(u8 *p, u32 v) { p16(p, v >> 16); p16(p + 2, v); }
static u32 add(const u8 *p, u32 n, u32 s) { for (u32 i = 0; i < n; i++) s += i & 1 ? p[i] : (u32)p[i] << 8; return s; }
static u32 end(u32 s) { while (s >> 16) s = (s >> 16) + (s & 0xffff); return ~s & 0xffff; }
static const u8 MAC[6] = { 2, 0, 0, 0, 0, 1 }, HER[6] = { 2, 0, 0, 0, 0, 9 };
#define ME 0x0a000002u
#define CLIENT 0x0a000009u

static void give(u8 *f, u32 n) { u8 *copy = malloc(n); memcpy(copy, f, n); net_frame(copy, n); free(copy); }   // osobny przydział, żeby każde wyjście za pakiet było widać
static void ip_frame(u8 *f, u32 from, u32 to, u32 proto, u32 n) {
    memcpy(f, MAC, 6); memcpy(f + 6, HER, 6); p16(f + 12, 0x800);
    u8 *p = f + 14; memset(p, 0, 20); p[0] = 0x45; p16(p + 2, 20 + n); p[8] = 64; p[9] = (u8)proto; p32(p + 12, from); p32(p + 16, to); p16(p + 10, end(add(p, 20, 0)));
}
static void tcp_frame(u8 *f, u32 rport, u32 seq, u32 ack, u32 flags, u32 wnd, const u8 *d, u32 n) {
    u8 *t = f + 34; memset(t, 0, 20); p16(t, rport); p16(t + 2, 80); p32(t + 4, seq); p32(t + 8, ack); t[12] = 0x50; t[13] = (u8)flags; p16(t + 14, wnd);
    if (n) memcpy(t + 20, d, n);
    u8 ps[12]; p32(ps, CLIENT); p32(ps + 4, ME); ps[8] = 0; ps[9] = 6; p16(ps + 10, 20 + n);
    p16(t + 16, end(add(t, 20 + n, add(ps, 12, 0))));
    ip_frame(f, CLIENT, ME, 6, 20 + n);
}
static void dhcp(void) {
    wire_count = 0; net_tick();
    for (int kind = 2; kind <= 5; kind += 3) {
        u8 f[400] = { 0 }; u8 *u = f + 34, *b = u + 8;
        p16(u, 67); p16(u + 2, 68); p16(u + 4, 8 + 260);
        b[0] = 2; memcpy(b + 4, wire[0] + 14 + 20 + 8 + 4, 4); p32(b + 16, ME); memcpy(b + 28, MAC, 6); p32(b + 236, 0x63825363);
        u8 *o = b + 240; *o++ = 53; *o++ = 1; *o++ = (u8)kind; *o++ = 54; *o++ = 4; p32(o, 0x0a000001); o += 4; *o = 255;
        ip_frame(f, 0x0a000001, 0xffffffff, 17, 268); give(f, 14 + 20 + 268);
    }
    if (address != ME) { puts("DHCP nie dał adresu"); exit(1); }
}

// Całe połączenie przez łącze, które gubi, powtarza i przestawia pakiety. Serwer odsyła to, co dostał.
static int echo(u32 total, u32 loss, u32 wnd_max) {
    static u8 out[1 << 20], in[1 << 20];
    for (u32 i = 0; i < total; i++) out[i] = (u8)(rnd() >> 3);
    u32 rport = 1024 + rnd() % 60000, isn = rnd(), una = isn + 1, rcv = 0, got = 0, done_ack = 0, fin_seen = 0, got_synack = 0;
    int conn = -1, closed = 0;
    u8 f[1514];
    for (u32 step = 0; step < 400000; step++) {
        clock_now += 1 + rnd() % 3;
        if (!got_synack) { if (step % 300 == 0) { tcp_frame(f, rport, isn, 0, 2, 65535, 0, 0); if (rnd() % 100 >= loss) give(f, 54); } }
        else if (step % 7 == 0) {
            u32 off = una - isn - 1, room = 20000;
            u32 wnd = wnd_max ? rnd() % wnd_max : 65535;
            if (off < total) for (u32 k = 0; k < 4 && off + k * 536 < total; k++) {
                u32 n = total - off - k * 536 < 536 ? total - off - k * 536 : 536; if (k * 536 > room) break;
                tcp_frame(f, rport, una + k * 536, rcv, 16, wnd, out + off + k * 536, n); if (rnd() % 100 >= loss) give(f, 54 + n);
            } else { tcp_frame(f, rport, una, rcv, off == total ? 17 : 16, wnd, 0, 0); if (rnd() % 100 >= loss) give(f, 54); }
        }
        u32 ip;
        if (conn < 0) conn = net_accept(1, 80, &ip);
        if (conn >= 0 && !closed) {
            static u8 hold[5000]; static u32 held, at; if (step == 0) held = at = 0;
            if (at == held) { i64 n = net_read(1, (u32)conn, hold, 1 + rnd() % 5000, 0); if (n > 0) { held = (u32)n; at = 0; } else if (n == 0) { net_close(1, (u32)conn, 1); closed = 1; held = at = 0; } else if (n == -2) { puts("serwer zerwał połączenie"); return 0; } }
            if (at < held) { i64 n = net_write(1, (u32)conn, hold + at, held - at); if (n > 0) at += (u32)n; if (at == held) held = at = 0; }
        }
        net_tick(); net_flush();
        for (u32 i = 0; i < wire_count; i++) {
            u8 *t = wire[i] + 34; u32 n = wire_n[i] - 54, seq = g32(t + 4), flags = t[13];
            if (g16(wire[i] + 12) != 0x800 || wire[i][23] != 6 || g16(t + 2) != rport || rnd() % 100 < loss) continue;
            if (flags & 4) { printf("RST w kroku %u\n", step); return 0; }
            if (flags & 2) { if (g32(t + 8) == isn + 1 && !got_synack) { got_synack = 1; rcv = seq + 1; } continue; }
            if (!got_synack) continue;
            if ((int)(g32(t + 8) - una) > 0) una = g32(t + 8);
            if (seq == rcv) { if (got + n > total) { puts("za dużo danych"); return 0; } memcpy(in + got, t + 20, n); got += n; rcv += n; if (flags & 1 && !fin_seen) { rcv++; fin_seen = 1; } }
            else if ((int)(seq - rcv) < 0 && (int)(seq + n - rcv) > 0) { u32 o = rcv - seq; memcpy(in + got, t + 20 + o, n - o); got += n - o; rcv += n - o; if (flags & 1 && !fin_seen) { rcv++; fin_seen = 1; } }
        }
        wire_count = 0;
        if (fin_seen && una - isn - 1 == total + 1) { done_ack++; if (done_ack > 20) break; }
    }
    if (got != total || memcmp(in, out, total) || !fin_seen) { printf("dane się nie zgadzają: %u z %u, koniec %u\n", got, total, fin_seen); return 0; }
    for (int i = 0; i < 70; i++) { clock_now += 1000; net_tick(); }
    for (u32 i = 0; i < CONNS; i++) if (net_state(1, i)) { puts("połączenie zostało"); return 0; }
    return 1;
}

int main(int argc, char **argv) {
    u32 rounds = argc > 1 ? (u32)atoi(argv[1]) : 200000;
    net_start(MAC, 1500, malloc(NET_MEMORY));
    dhcp();
    if (!net_listen(1, 80) || net_listen(2, 80)) { puts("port"); return 1; }
    for (int i = 0; i < 60; i++) { u32 loss = (u32)i % 4 * 8, w = i % 3 == 2 ? 3000 : 0, n = i < 4 ? (u32)i : rnd() % 300000; if (!echo(n, loss, w)) { printf("nieudane: próba %d, %u B, strata %u%%\n", i, n, loss); return 1; } }
    puts("dane: dobrze");
    // Śmieci i prawie dobre pakiety.
    u8 f[1514];
    u32 seqs[16] = { 0 }, acks[16] = { 0 };
    for (u32 i = 0; i < rounds; i++) {
        clock_now += rnd() % 20 == 0 ? rnd() % 3000 : 0;
        u32 k = rnd() % 16, n = rnd() % 4 ? rnd() % 64 : rnd() % 1460, kind = rnd() % 10;
        u8 d[1460]; for (u32 j = 0; j < n; j++) d[j] = (u8)rnd();
        if (kind < 7) {
            u32 flags = rnd() % 3 ? 16 : rnd() & 63, seq = seqs[k] + (rnd() % 4 ? 0 : rnd() % 3000 - 1500), ack = acks[k] + (rnd() % 4 ? 0 : rnd() % 3000 - 1500);
            if (!acks[k] || rnd() % 50 == 0) { seqs[k] = seq = rnd(); flags = 2; n = 0; }
            tcp_frame(f, 2000 + k, seq, ack, flags, rnd() % 5 ? rnd() & 0xffff : 0, d, n);
            if (kind == 6) f[14 + rnd() % (40 + n)] ^= (u8)(1 << rnd() % 8);
            if (flags == 16 && kind < 6) seqs[k] += n;
            give(f, 54 + n);
        } else {
            for (u32 j = 0; j < 14 + n; j++) f[j] = (u8)rnd();
            memcpy(f, MAC, 6); f[6] &= 254; p16(f + 12, rnd() % 4 ? 0x800 : 0x806);
            if (kind == 7) { u32 m = n < 20 ? 20 : n; ip_frame(f, rnd(), ME, rnd() % 2 ? 1 : 6, m); for (u32 j = 34; j < 34 + m; j++) f[j] = (u8)rnd(); if (f[23] == 1) { f[34] = 8; f[35] = 0; p16(f + 36, 0); p16(f + 36, end(add(f + 34, m, 0))); } give(f, 34 + m); }
            else if (kind == 8) { u8 *u = f + 34; u32 m = 260 + rnd() % 200; for (u32 j = 0; j < m; j++) u[j] = (u8)rnd(); p16(u, 67); p16(u + 2, 68); p16(u + 4, rnd() % 4 ? m : rnd()); u[8] = 2; memcpy(u + 8 + 28, MAC, 6); p32(u + 8 + 236, 0x63825363); ip_frame(f, 0x0a000001, 0xffffffff, 17, m); give(f, 34 + m); }
            else give(f, 14 + n);
        }
        u32 ip; int c;
        if (rnd() % 8 == 0 && (c = net_accept(1, 80, &ip)) >= 0 && rnd() % 2) net_close(1, (u32)c, (int)(rnd() % 2));
        for (u32 j = 0; j < 3; j++) {
            u32 id = rnd() % 20; u8 *b = malloc(3000); u64 m = rnd() % 3000;
            memset(b, 1, 3000);
            switch (rnd() % 6) { case 0: net_read(1, id, b, m, rnd() % 2); break; case 1: case 2: net_write(1, id, b, m); break; case 3: net_state(1, id); break; case 4: if (rnd() % 20 == 0) net_close(1, id, (int)(rnd() % 2)); break; default: net_read(2, id, b, m, 0); }
            free(b);
        }
        if (rnd() % 4 == 0) net_tick();
        net_flush();
        for (u32 j = 0; j < wire_count; j++) { u8 *t = wire[j] + 34; if (wire_n[j] >= 54 && wire[j][23] == 6 && t[13] & 2) { u32 q = g16(t + 2) - 2000; if (q < 16) { acks[q] = g32(t + 4) + 1; seqs[q] = g32(t + 8); } } }
        wire_count = 0;
        if (rnd() % 20000 == 0) { net_drop(1); net_listen(1, 80); }
    }
    printf("losowe pakiety: %u, wysłane %lu: dobrze\n", rounds, sent);
    return 0;
}
