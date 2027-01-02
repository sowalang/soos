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
#define GATE 0x0a000001u
#define FAR 0x5db8d822u
static u32 peer = CLIENT, port = 80;     // z kim rozmawia i na którym porcie

static void give(u8 *f, u32 n) { u8 *copy = malloc(n); memcpy(copy, f, n); net_frame(copy, n); free(copy); }   // osobny przydział, żeby każde wyjście za pakiet było widać
static void ip_frame(u8 *f, u32 from, u32 to, u32 proto, u32 n) {
    memcpy(f, MAC, 6); memcpy(f + 6, HER, 6); p16(f + 12, 0x800);
    u8 *p = f + 14; memset(p, 0, 20); p[0] = 0x45; p16(p + 2, 20 + n); p[8] = 64; p[9] = (u8)proto; p32(p + 12, from); p32(p + 16, to); p16(p + 10, end(add(p, 20, 0)));
}
static void tcp_frame(u8 *f, u32 rport, u32 seq, u32 ack, u32 flags, u32 wnd, const u8 *d, u32 n) {
    u8 *t = f + 34; memset(t, 0, 20); p16(t, rport); p16(t + 2, port); p32(t + 4, seq); p32(t + 8, ack); t[12] = 0x50; t[13] = (u8)flags; p16(t + 14, wnd);
    if (n) memcpy(t + 20, d, n);
    u8 ps[12]; p32(ps, peer); p32(ps + 4, ME); ps[8] = 0; ps[9] = 6; p16(ps + 10, 20 + n);
    p16(t + 16, end(add(t, 20 + n, add(ps, 12, 0))));
    ip_frame(f, peer, ME, 6, 20 + n);
}
static void dhcp(void) {
    wire_count = 0; net_tick();
    for (int kind = 2; kind <= 5; kind += 3) {
        u8 f[400] = { 0 }; u8 *u = f + 34, *b = u + 8;
        p16(u, 67); p16(u + 2, 68); p16(u + 4, 8 + 282);
        b[0] = 2; memcpy(b + 4, wire[0] + 14 + 20 + 8 + 4, 4); p32(b + 16, ME); memcpy(b + 28, MAC, 6); p32(b + 236, 0x63825363);
        u8 *o = b + 240; *o++ = 53; *o++ = 1; *o++ = (u8)kind; *o++ = 54; *o++ = 4; p32(o, GATE); o += 4;
        *o++ = 1; *o++ = 4; p32(o, 0xffffff00); o += 4; *o++ = 3; *o++ = 4; p32(o, GATE); o += 4; *o++ = 6; *o++ = 8; p32(o, GATE); p32(o + 4, 0x08080808); o += 8; *o = 255;
        ip_frame(f, GATE, 0xffffffff, 17, 290); give(f, 14 + 20 + 290);
    }
    if (address != ME) { puts("DHCP nie dał adresu"); exit(1); }
}

// Odpowiada na pytania ARP i DNS. how: 0 podaje adres peer, 1 nie ma takiej nazwy, 2 milczy, 3 odpowiada źle.
static u32 asked_arp, asked_dns;
static void answer(u32 loss, int how) {
    for (u32 i = 0; i < wire_count; i++) {
        u8 *w = wire[i], f[1514];
        if (g16(w + 12) == 0x806 && w[21] == 1) {
            u32 ip = g32(w + 38);
            asked_arp = ip;
            if (rnd() % 100 < loss) continue;
            memcpy(f, MAC, 6); memcpy(f + 6, HER, 6); memcpy(f + 12, w + 12, 10); f[21] = 2; memcpy(f + 22, HER, 6); p32(f + 28, ip); memcpy(f + 32, MAC, 6); p32(f + 38, ME);
            give(f, 42);
        }
        if (g16(w + 12) == 0x800 && w[23] == 17 && g16(w + 36) == 53) {
            u32 n = g16(w + 38) - 8, more = 0;
            u8 *d = f + 42;
            asked_dns++;
            if (rnd() % 100 < loss || how == 2) continue;
            memcpy(d, w + 42, n); d[2] = 0x81; d[3] = how == 1 ? 3 : 0;
            if (how != 1) {
                // Najpierw CNAME, a dopiero potem adres, tak jak u dużych dostawców.
                static const u8 alias[] = { 0xc0, 12, 0, 5, 0, 1, 0, 0, 0, 60, 0, 4, 1, 'x', 0xc0, 12 };
                u8 *a = d + n; memcpy(a, alias, 16); a += 16; a[0] = 0xc0; a[1] = 12; p16(a + 2, 1); p16(a + 4, 1); p32(a + 6, 60); p16(a + 10, 4); p32(a + 12, peer);
                d[7] = 2; more = 32;
            }
            u32 to = g16(w + 34), all = 8 + n + more;
            if (how == 3) { u32 k = rnd() % 5; if (k == 0) d[0] ^= 1; if (k == 1) to ^= 1; if (k == 2) d[13] ^= 1; if (k == 3) d[2] = 1; if (k == 4) p32(d + n + 28, 0x7f000001); }
            p16(f + 34, 53); p16(f + 36, to); p16(f + 38, all); p16(f + 40, 0);
            u8 ps[12]; p32(ps, g32(w + 30)); p32(ps + 4, ME); ps[8] = 0; ps[9] = 17; p16(ps + 10, all);
            if (rnd() % 2) p16(f + 40, end(add(f + 34, all, add(ps, 12, 0))));
            ip_frame(f, g32(w + 30), ME, 17, all); give(f, 34 + all);
        }
    }
}

// Całe połączenie przez łącze, które gubi, powtarza i przestawia pakiety. Program odsyła to, co dostał. Z nazwą łączy się program, a bez niej klient.
static int echo(u32 total, u32 loss, u32 wnd_max, const char *name) {
    static u8 out[1 << 20], in[1 << 20];
    for (u32 i = 0; i < total; i++) out[i] = (u8)(rnd() >> 3);
    u32 rport = 1024 + rnd() % 60000, isn = rnd(), una = isn + 1, rcv = 0, got = 0, done_ack = 0, fin_seen = 0, got_synack = 0;
    int conn = -1, closed = 0, tries = 0, called = 0;
    u8 f[1514];
    wire_count = 0;     // pakiety z końca poprzedniej próby
    if (name) { rport = 5432; port = 0; conn = net_connect(1, name, rport); if (conn < 0) { puts("brak miejsca"); return 0; } }
    else { peer = CLIENT; port = 80; }
    for (u32 step = 0; step < 400000; step++) {
        clock_now += 1 + rnd() % 3;
        if (!got_synack && name) { if (called && step % 300 == 0) { tcp_frame(f, rport, isn, rcv, 18, 65535, 0, 0); if (rnd() % 100 >= loss) give(f, 54); } }
        else if (!got_synack) { if (step % 300 == 0) { tcp_frame(f, rport, isn, 0, 2, 65535, 0, 0); if (rnd() % 100 >= loss) give(f, 54); } }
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
        // Przy dużych stratach łączenie może się nie udać, a wtedy program próbuje jeszcze raz.
        if (name && !got_synack && net_state(1, (u32)conn) & 8) {
            if (!loss || net_state(1, (u32)conn) >> 4 != 2 || ++tries > 20) { printf("bez połączenia: %u\n", net_state(1, (u32)conn)); return 0; }
            net_close(1, (u32)conn, 1); conn = net_connect(1, name, rport); called = 0; port = 0;
        }
        if (conn >= 0 && !closed) {
            static u8 hold[5000]; static u32 held, at; if (step == 0) held = at = 0;
            if (at == held) { i64 n = net_read(1, (u32)conn, hold, 1 + rnd() % 5000, 0); if (n > 0) { held = (u32)n; at = 0; } else if (n == 0) { net_close(1, (u32)conn, 1); closed = 1; held = at = 0; } else if (n == -2) { puts("serwer zerwał połączenie"); return 0; } }
            if (at < held) { i64 n = net_write(1, (u32)conn, hold + at, held - at); if (n > 0) at += (u32)n; if (at == held) held = at = 0; }
        }
        net_tick(); net_flush();
        if (name) answer(loss, 0);
        for (u32 i = 0; i < wire_count; i++) {
            u8 *t = wire[i] + 34; u32 n = wire_n[i] - 54, seq = g32(t + 4), flags = t[13];
            if (g16(wire[i] + 12) != 0x800 || wire[i][23] != 6 || g16(t + 2) != rport || rnd() % 100 < loss) continue;
            if (flags & 4) { printf("RST w kroku %u\n", step); return 0; }
            if (name && g32(wire[i] + 30) != peer) { puts("zły adres"); return 0; }
            if (name && flags & 2) { if (flags != 2 || t[20] != 2 || g16(t + 22) != 1460) { puts("zły początek"); return 0; } called = 1; port = g16(t); rcv = seq + 1; continue; }
            if (name && !got_synack && g32(t + 8) == isn + 1) { got_synack = 1; una = isn + 1; }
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

// Łączenie, które ma się nie udać. Zwraca powód z net_state.
static u32 dial(const char *name, int how, int knock) {
    u8 f[1514];
    int c = net_connect(1, name, 5432);
    if (c < 0) return 99;
    asked_dns = 0;
    for (u32 step = 0; step < 12000 && !(net_state(1, (u32)c) & 8); step++) {
        clock_now++;
        wire_count = 0; net_tick(); net_flush(); answer(0, how);
        for (u32 i = 0; i < wire_count; i++) {
            u8 *t = wire[i] + 34;
            if (g16(wire[i] + 12) != 0x800 || wire[i][23] != 6 || knock == 0) continue;
            port = g16(t);
            // Obcy nie zna numeru, więc jego odmowa się nie liczy.
            tcp_frame(f, 5432, 0, g32(t + 4) + (knock == 1 ? 1 : 77), 20, 0, 0, 0); give(f, 54);
        }
    }
    u32 why = net_state(1, (u32)c);
    net_close(1, (u32)c, 1);
    return (why & 15) == 15 ? why >> 4 : 98;
}
static int outgoing(void) {
    static const struct { const char *name; u32 peer, arp; int how, knock; u32 why, dns; } cases[] = {
        { "db.webid.pl", FAR, GATE, 0, 1, 1, 1 }, { "db.webid.pl", FAR, GATE, 0, 2, 2, 1 }, { "db.webid.pl", FAR, GATE, 0, 0, 2, 1 }, { "nie.ma", FAR, GATE, 1, 0, 3, 1 },
        { "milczy.pl", FAR, GATE, 2, 0, 2, 4 }, { "93.184.216.34", FAR, GATE, 0, 1, 1, 0 }, { "10.0.0.9", CLIENT, CLIENT, 0, 1, 1, 0 },
    };
    for (u32 i = 0; i < sizeof cases / sizeof *cases; i++) {
        clock_now += 120000; asked_arp = 0; peer = cases[i].peer;
        u32 why = dial(cases[i].name, cases[i].how, cases[i].knock);
        // Serwer za bramą: pakiet idzie do karty bramy. Serwer obok: prosto do niego. hw_send udaje czasem brak miejsca, więc pytań DNS może być więcej, ale nie mniej.
        if (why != cases[i].why || asked_arp != cases[i].arp || (asked_dns < cases[i].dns) || (!cases[i].dns && asked_dns)) { printf("łączenie %u: powód %u, ARP %x, DNS %u\n", i, why, asked_arp, asked_dns); return 0; }
    }
    // Zła odpowiedź: obcy numer, port, pytanie, samo pytanie zamiast odpowiedzi albo adres 127.0.0.1. Serwer odmawia, więc powód 1 znaczyłby, że program się z nim połączył.
    peer = FAR;
    for (int i = 0; i < 200; i++) { clock_now += 120000; u32 why = dial("db.webid.pl", 3, 1); if (why != 2 && why != 3) { printf("przyjęta zła odpowiedź DNS: powód %u\n", why); return 0; } }
    static const char *bad[] = { "", ".", "a..b", "a.", "127.0.0.1", "0.0.0.0", "224.0.0.1", "10.0.0.2", "10.0.0.256", "1.2.3", "7",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.pl" };
    for (u32 i = 0; i < sizeof bad / sizeof *bad; i++) if (net_connect(1, bad[i], 1) != -1) { printf("przyjęta nazwa %s\n", bad[i]); return 0; }
    if (net_connect(1, "a.pl", 0) != -1 || net_connect(1, "a.pl", 65536) != -1) { puts("przyjęty port"); return 0; }
    // Jeden program nie zajmie wszystkich miejsc, a drugiemu to nie przeszkadza.
    for (int i = 0; i < 32; i++) if (net_connect(1, "a.pl", 1) < 0) { puts("za mało połączeń"); return 0; }
    if (net_connect(1, "a.pl", 1) != -1 || net_connect(2, "a.pl", 1) < 0) { puts("za dużo połączeń"); return 0; }
    net_drop(1); net_drop(2);
    net_listen(1, 80);
    return 1;
}
// Prawie dobre odpowiedzi na własne pytania programu: ARP, DNS i początek połączenia.
static void strangers(u32 rounds) {
    u8 f[1514];
    for (u32 i = 0; i < rounds; i++) {
        clock_now += rnd() % 8 == 0 ? rnd() % 1500 : 1;
        if (rnd() % 12 == 0) net_connect(1, rnd() % 3 ? "db.webid.pl" : "10.0.0.9", 1 + rnd() % 3);
        peer = rnd() % 3 ? FAR : CLIENT;
        net_tick(); net_flush();
        answer(rnd() % 3 * 40, (int)(rnd() % 8 ? 0 : 1 + rnd() % 3));
        for (u32 k = 0; k < wire_count; k++) {
            u8 *w = wire[k], *t = w + 34;
            u32 n = wire_n[k];
            if (rnd() % 4 == 0) { memcpy(f, w, n); memcpy(f, MAC, 6); memcpy(f + 6, HER, 6); f[14 + rnd() % (n - 14)] ^= (u8)(1 << rnd() % 8); give(f, n); }
            if (g16(w + 12) != 0x800) continue;
            if (w[23] == 17 && rnd() % 2) {     // odpowiedź DNS ze śmieciami w środku i obciętą długością
                u32 d = n - 42, m = d + rnd() % 200, cut = rnd() % 3 ? m : rnd() % (m + 1);
                memcpy(f + 42, w + 42, d); for (u32 j = d; j < m; j++) f[42 + j] = rnd() % 3 ? (u8)(rnd() % 6) : (u8)rnd();
                f[44] = 0x81; f[49] = (u8)(rnd() % 4); p16(f + 34, 53); p16(f + 36, g16(t)); p16(f + 38, 8 + cut); p16(f + 40, 0);
                ip_frame(f, g32(w + 30), ME, 17, 8 + cut); give(f, 42 + cut);
            }
            if (w[23] == 6) {
                u8 d[64]; u32 m = rnd() % 64; for (u32 j = 0; j < m; j++) d[j] = (u8)rnd();
                port = g16(t); peer = g32(w + 30);
                u32 flags = t[13] & 2 && rnd() % 5 ? 18 : rnd() % 3 ? 16 : rnd() & 63, seq = t[13] & 2 ? rnd() : g32(t + 8);
                tcp_frame(f, g16(t + 2), seq + (rnd() % 6 ? 0 : rnd() % 9 - 4), g32(t + 4) + (t[13] & 2 ? 1 : n - 54) + (rnd() % 6 ? 0 : rnd() % 9 - 4), flags, rnd() & 0xffff, d, m);
                if (rnd() % 3 == 0) { f[46] = (u8)(0x50 + (rnd() % 4 << 4)); p16(f + 50, 0); u8 ps[12]; p32(ps, peer); p32(ps + 4, ME); ps[8] = 0; ps[9] = 6; p16(ps + 10, 20 + m); p16(f + 50, end(add(f + 34, 20 + m, add(ps, 12, 0)))); }
                give(f, 54 + m);
            }
        }
        wire_count = 0;
        u32 id = rnd() % 40; u8 *b = malloc(3000); u64 m = rnd() % 3000;
        memset(b, 1, 3000);
        if (rnd() % 2) net_read(1, id, b, m, rnd() % 2);
        if (rnd() % 2) net_write(1, id, b, m);
        if (net_state(1, id) & 8 || rnd() % 30 == 0) net_close(1, id, (int)(rnd() % 4));
        free(b);
        if (rnd() % 20000 == 0) net_drop(1);
    }
    net_drop(1); net_listen(1, 80);
    for (int i = 0; i < 70; i++) { clock_now += 1000; net_tick(); }
    peer = CLIENT; port = 80;
}

int main(int argc, char **argv) {
    u32 rounds = argc > 1 ? (u32)atoi(argv[1]) : 200000;
    net_start(MAC, 1500, malloc(NET_MEMORY));
    dhcp();
    if (!net_listen(1, 80) || net_listen(2, 80)) { puts("port"); return 1; }
    for (int i = 0; i < 60; i++) { u32 loss = (u32)i % 4 * 8, w = i % 3 == 2 ? 3000 : 0, n = i < 4 ? (u32)i : rnd() % 300000; if (!echo(n, loss, w, 0)) { printf("nieudane: próba %d, %u B, strata %u%%\n", i, n, loss); return 1; } }
    puts("dane: dobrze");
    if (!outgoing()) return 1;
    for (int i = 0; i < 60; i++) {
        u32 loss = (u32)i % 4 * 8, w = i % 3 == 2 ? 3000 : 0, n = i < 4 ? (u32)i : rnd() % 300000;
        peer = i % 2 ? FAR : CLIENT;
        if (!echo(n, loss, w, i % 2 ? "db.webid.pl" : "10.0.0.9")) { printf("nieudane połączenie z programu: próba %d, %u B, strata %u%%\n", i, n, loss); return 1; }
    }
    strangers(rounds / 2);
    puts("połączenia z programu: dobrze");
    peer = CLIENT; port = 80;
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
