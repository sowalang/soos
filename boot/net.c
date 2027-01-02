// Każdy bajt pakietu pisze obcy człowiek. Dlatego długości są sprawdzane przed każdym odczytem, a pakiet, który choć trochę nie pasuje, znika bez odpowiedzi.
// Uproszczenia: bez IPv6, kawałkowania IP i SACK. Odpowiedź idzie pod adres karty, z której przyszedł pakiet. Pytania ARP i DNS wysyła tylko program, który sam się łączy.
#include "net.h"

typedef struct {
    u8 used, app, accepted, dead, peer_fin, fin, need_ack, rtt_on, recovering, ws, mac[6];   // fin: 1 czeka, 2 wysłany, 3 potwierdzony
    u8 out, opening, why;       // out: łączył się program. opening: 1 pyta o adres z nazwy, 2 czeka na odpowiedź serwera. why: jak w net_state
    u32 rip, rcv, una, nxt, max, wl1, recover, wnd, cwnd, slow, mss, dup, tries, rto, srtt, rttvar, rtt_seq;
    u32 rx_at, rx_n, tx_at, tx_n, port, rport, ask;     // ask: numer pytania DNS i port, z którego wyszło
    int owner;
    u64 timer, last, closed, rtt_at, probe;
} Conn;
typedef struct { int owner; u32 port; } Listener;
static Conn conns[CONNS];
static Listener listeners[8];
static u8 *buffers, my_mac[6];
static u32 my_ip, mask, gateway, resolvers[2];   // z DHCP
static u64 secret[2];

static u8 *rx(Conn *c) { return buffers + (u64)(c - conns) * (RX + TX); }
static u8 *tx(Conn *c) { return rx(c) + RX; }
static u32 get16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
static u32 get32(const u8 *p) { return get16(p) << 16 | get16(p + 2); }
static void put16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void put32(u8 *p, u32 v) { put16(p, v >> 16); put16(p + 2, v); }
static u32 least(u32 a, u32 b) { return a < b ? a : b; }
static u32 most(u32 a, u32 b) { return a > b ? a : b; }
static int before(u32 a, u32 b) { return (int)(a - b) < 0; }   // numery bajtów w TCP zawijają się po 4 GB
static u32 sum(const u8 *p, u32 n, u32 s) {
    for (; n > 1; p += 2, n -= 2) s += get16(p);
    return n ? s + ((u32)p[0] << 8) : s;
}
static u32 fold(u32 s) { s = (s >> 16) + (s & 0xffff); s += s >> 16; return ~s & 0xffff; }

// ---------- wysyłanie ----------
static u8 frame[1514];
static u32 largest = 1460;      // najwięcej danych w jednym segmencie TCP
static int send_ip(const u8 *mac, u32 from, u32 to, u32 proto, u32 n) {
    static u32 id;
    u8 *ip = frame + 14;
    memcpy(frame, mac, 6); memcpy(frame + 6, my_mac, 6); put16(frame + 12, 0x0800);
    ip[0] = 0x45; ip[1] = 0; put16(ip + 2, 20 + n); put16(ip + 4, id++); put16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = (u8)proto; put16(ip + 10, 0); put32(ip + 12, from); put32(ip + 16, to);
    put16(ip + 10, fold(sum(ip, 20, 0)));
    return hw_send(frame, 34 + n);
}
#define FIN 1
#define SYN 2
#define RST 4
#define PSH 8
#define ACK 16
// Treść segmentu jest już w frame, za nagłówkiem o długości head.
static int send_tcp(const u8 *mac, u32 to, u32 port, u32 rport, u32 seq, u32 ack, u32 flags, u32 window, u32 head, u32 n) {
    u8 *t = frame + 34;
    put16(t, port); put16(t + 2, rport); put32(t + 4, seq); put32(t + 8, ack);
    t[12] = (u8)(head << 2); t[13] = (u8)flags; put16(t + 14, window); put32(t + 16, 0);
    u32 s = (my_ip >> 16) + (my_ip & 0xffff) + (to >> 16) + (to & 0xffff) + 6 + head + n;
    put16(t + 16, fold(sum(t, head + n, s)));
    return send_ip(mac, my_ip, to, 6, head + n);
}
static int emit(Conn *c, u32 seq, u32 n, u32 flags) {
    u8 *to = frame + 54, *from = tx(c);
    u32 at = (c->tx_at + (seq - c->una)) % TX, first = least(n, TX - at);
    memcpy(to, from + at, first); memcpy(to + first, from, n - first);
    if (!send_tcp(c->mac, c->rip, c->port, c->rport, seq, c->rcv, flags | ACK, RX - c->rx_n, 20, n)) return 0;
    c->need_ack = 0;
    return 1;
}
static void output(Conn *c) {
    u32 window = least(c->wnd, c->cwnd);
    for (;;) {
        u32 out = c->nxt - c->una;
        if (out > c->tx_n || c->fin == 3) return;   // koniec już poszedł
        u32 left = c->tx_n - out, room = window > out ? window - out : 0, n = least(least(left, c->mss), room);
        int fin = c->fin && n == left;
        if (!n && !fin) return;
        if (n && n < c->mss && n < left && out) return;   // lepiej poczekać na całe okno niż słać okruchy
        if (!emit(c, c->nxt, n, (fin ? FIN : 0) | (n == left ? PSH : 0))) return;
        if (!c->rtt_on && c->nxt == c->max) { c->rtt_on = 1; c->rtt_seq = c->nxt + n; c->rtt_at = now_ms(); }
        c->nxt += n + (u32)fin;
        if (fin) c->fin = 2;
        if (before(c->max, c->nxt)) c->max = c->nxt;
        if (!c->timer) c->timer = now_ms() + c->rto;
        if (fin) return;
    }
}

// ---------- połączenia ----------
static void kill(Conn *c, int tell) {
    if (!c->used || c->dead) return;
    if (tell && !c->opening) send_tcp(c->mac, c->rip, c->port, c->rport, c->nxt, c->rcv, RST | ACK, 0, 20, 0);
    c->dead = 1; c->timer = 0;
    if (c->app) net_event(c->owner); else c->used = 0;
}
// Zwalnia miejsce, gdy obie strony skończyły. Chwilę czeka, bo ostatnie potwierdzenie mogło zginąć.
static int finished(const Conn *c) { return !c->app && c->fin == 3 && c->peer_fin; }
static void settle(Conn *c) { if (finished(c)) { c->timer = 0; c->closed = now_ms() - 58000; } }

// SipHash-2-4. Bez klucza nikt nie zgadnie numeru, od którego zaczyna połączenie.
static u64 turn(u64 x, int b) { return x << b | x >> (64 - b); }
static u64 siphash(const u64 *m, int n) {
    u64 a = secret[0] ^ 0x736f6d6570736575UL, b = secret[1] ^ 0x646f72616e646f6dUL, c = secret[0] ^ 0x6c7967656e657261UL, d = secret[1] ^ 0x7465646279746573UL;
    for (int i = 0; i <= n + 2; i++) {
        u64 w = i < n ? m[i] : i == n ? (u64)n << 59 : 0;
        if (i <= n) d ^= w;
        if (i == n + 1) c ^= 255;
        for (int k = 0; k < 2; k++) {
            a += b; b = turn(b, 13) ^ a; a = turn(a, 32); c += d; d = turn(d, 16) ^ c;
            a += d; d = turn(d, 21) ^ a; c += b; b = turn(b, 17) ^ c; c = turn(c, 32);
        }
        if (i <= n) a ^= w;
    }
    return a ^ b ^ c ^ d;
}
// Serwer nie pamięta początku połączenia, tylko wpisuje wszystko w swój pierwszy numer: 24 bity podpisu, 2 bity minuty, 2 rozmiaru i 4 skali.
// Połowa podpisu nie obejmuje numeru klienta. Gdy tylko ona pasuje, zginął początek danych i trzeba poczekać, aż klient go powtórzy.
// Ktoś, kto zaczyna miliony połączeń z cudzych adresów, nie zajmuje więc ani bajtu pamięci.
static const u32 sizes[4] = { 536, 1220, 1400, 1460 };
static u32 cookie(u32 ip, u32 rport, u32 port, u32 isn, u64 minute, u32 extra) {
    u64 m[4] = { (u64)ip << 32 | my_ip, (u64)rport << 48 | (u64)port << 32, minute << 8 | extra, isn };
    return (u32)siphash(m, 3) << 20 | ((u32)siphash(m, 4) & 0xfff) << 8 | (u32)(minute & 3) << 6 | extra;
}
static Listener *listener(u32 port) { for (int i = 0; i < 8; i++) if (listeners[i].port == port) return &listeners[i]; return 0; }

// Rozmiar segmentu i skala okna z pierwszego pakietu drugiej strony. Skala 15: nie umie skalować.
static int options(const u8 *t, u32 head, u32 *mss, u32 *scale) {
    *mss = 536; *scale = 15;
    for (u32 i = 20; i < head && t[i];) {
        if (t[i] == 1) { i++; continue; }
        if (i + 1 >= head || t[i + 1] < 2 || i + t[i + 1] > head) return 0;
        if (t[i] == 2 && t[i + 1] == 4) *mss = get16(t + i + 2);
        if (t[i] == 3 && t[i + 1] == 3) *scale = least(t[i + 2], 14);
        i += t[i + 1];
    }
    return 1;
}
static void my_options(int scale) {
    u8 *o = frame + 54;
    o[0] = 2; o[1] = 4; put16(o + 2, largest);
    if (scale) { o[4] = 1; o[5] = 3; o[6] = 3; o[7] = 0; }
}
static void answer_syn(const u8 *mac, u32 ip, const u8 *t, u32 head) {
    u32 mss, scale, size = 0, isn = get32(t + 4);
    if (!options(t, head, &mss, &scale)) return;
    while (size < 3 && sizes[size + 1] <= least(mss, largest)) size++;
    my_options(scale < 15);
    send_tcp(mac, ip, get16(t + 2), get16(t), cookie(ip, get16(t), get16(t + 2), isn, now_ms() / 60000, size << 4 | scale), isn + 1, SYN | ACK, RX, scale < 15 ? 28 : 24, 0);
}
// Wolne miejsce na połączenie albo 0. Gdy miejsca nie ma, odpada połączenie już skończone, a jak takich nie ma, to takie, na którym najdłużej nic się nie działo.
// O tym drugim musi się jeszcze dowiedzieć program, więc nowe wejdzie dopiero za następnym razem. Połączeń, które otworzył program, obcy tak nie zamknie.
static Conn *place(void) {
    Conn *to = 0, *idle = 0, *over = 0;
    for (int i = CONNS - 1; i >= 0; i--) {
        Conn *x = &conns[i], **oldest = finished(x) ? &over : &idle;
        if (!x->used) to = x;
        else if (!x->dead && !(x->out && x->app) && (!*oldest || x->last < (*oldest)->last)) *oldest = x;
    }
    if (!to && over) { kill(over, 0); to = over; }
    if (!to && idle) kill(idle, 1);
    return to;
}
static Conn *open_conn(const u8 *mac, u32 ip, const u8 *t) {
    Listener *l = listener(get16(t + 2));
    u32 seq = get32(t + 4), ack = get32(t + 8), c = ack - 1, extra = c & 63;
    u64 minute = now_ms() / 60000, age = (minute - (c >> 6 & 3)) & 3;
    if (!l || age > 1 || age > minute) return 0;
    u32 good = cookie(ip, get16(t), get16(t + 2), seq - 1, minute - age, extra);
    if (c != good) return c >> 20 == good >> 20 ? (Conn *)-1 : 0;
    Conn *to = place();
    if (!to) return (Conn *)-1;
    u32 scale = extra & 15;
    *to = (Conn){ .used = 1, .app = 1, .ws = (u8)(scale == 15 ? 0 : scale), .rip = ip, .rcv = seq, .una = ack, .nxt = ack, .max = ack, .wl1 = seq, .mss = sizes[extra >> 4],
        .port = get16(t + 2), .rport = get16(t), .owner = l->owner, .rto = 1000, .slow = TX, .last = now_ms() };
    to->cwnd = 10 * to->mss;
    memcpy(to->mac, mac, 6);
    net_event(l->owner);
    return to;
}

static void acked(Conn *c, u32 ack) {
    u32 n = ack - c->una, data = least(n, c->tx_n);
    c->tx_at = (c->tx_at + data) % TX; c->tx_n -= data;
    c->una = ack;
    if (before(c->nxt, ack)) c->nxt = ack;
    if (n > data) c->fin = 3;
    if (c->rtt_on && !before(ack, c->rtt_seq)) {
        u32 r = most(1, (u32)least(60000, (u32)(now_ms() - c->rtt_at)));
        c->rtt_on = 0;
        if (!c->srtt) { c->srtt = r * 8; c->rttvar = r * 2; }
        else { u32 s = c->srtt / 8, d = s > r ? s - r : r - s; c->rttvar += d; c->rttvar -= c->rttvar / 4; c->srtt += r; c->srtt -= s; }
    }
    // Klient znów potwierdza, więc czas ponawiania wraca do zmierzonego, a zamknięte połączenie ma kolejną minutę na resztę danych.
    c->rto = c->srtt ? most(200, least(60000, c->srtt / 8 + most(10, c->rttvar))) : 1000;
    c->tries = 0; c->dup = 0; c->closed = now_ms();
    if (c->recovering && before(ack, c->recover)) { emit(c, c->una, least(c->tx_n, c->mss), 0); }   // zginęło więcej niż jeden segment
    else if (c->recovering) { c->recovering = 0; c->cwnd = c->slow; }
    else c->cwnd = least(4 * TX, c->cwnd + (c->cwnd < c->slow ? least(n, 2 * c->mss) : most(1, c->mss * c->mss / c->cwnd)));
    c->timer = c->una == c->max ? 0 : now_ms() + c->rto;
    if (c->app) net_event(c->owner);
    settle(c);
}
static void segment(Conn *c, const u8 *t, u32 head, u32 n) {
    u32 flags = t[13], seq = get32(t + 4), ack = get32(t + 8), wnd = get16(t + 14) << c->ws;
    const u8 *d = t + head;
    if (c->dead) return;
    if (flags & RST) { if (seq == c->rcv) kill(c, 0); return; }   // tylko dokładny numer, bo inaczej obcy mógłby zerwać połączenie
    if (flags & SYN) { c->need_ack = 1; return; }
    if (!(flags & ACK)) return;
    // Numery muszą pasować do tego, co naprawdę wysłaliśmy i na co czekamy.
    if (before(c->max, ack) || before(ack, c->una - TX) || before(c->rcv + RX, seq)) { c->need_ack = 1; return; }
    c->last = now_ms();
    if (before(c->una, ack)) { c->wnd = wnd; c->wl1 = seq; acked(c, ack); }
    else if (ack == c->una) {
        if (n == 0 && wnd == c->wnd && c->una != c->max && !(flags & FIN)) {
            if (++c->dup == 3 && !c->recovering) {
                c->slow = most((c->max - c->una) / 2, 2 * c->mss); c->cwnd = c->slow + 3 * c->mss;
                c->recovering = 1; c->recover = c->max; c->rtt_on = 0;
                emit(c, c->una, least(c->tx_n, c->mss), c->tx_n == 0 ? FIN : 0);
            } else if (c->dup > 3) c->cwnd += c->mss;
        }
        if (!before(seq, c->wl1)) { if (!c->wnd && wnd) c->nxt = c->una; c->wnd = wnd; c->wl1 = seq; }
    }
    if (!n && !(flags & FIN)) { if (before(seq, c->rcv)) c->need_ack = 1; return; }
    c->need_ack = 1;
    if (before(c->rcv, seq)) return;   // luka: klient wyśle brakujący kawałek jeszcze raz
    u32 old = c->rcv - seq;
    if (old > n || c->peer_fin) return;
    d += old; n -= old;
    u32 take = c->app ? least(n, RX - c->rx_n) : n, at = (c->rx_at + c->rx_n) % RX, first = least(take, RX - at);
    if (c->app) { memcpy(rx(c) + at, d, first); memcpy(rx(c), d + first, take - first); c->rx_n += take; }
    c->rcv += take;
    if (flags & FIN && take == n) { c->rcv++; c->peer_fin = 1; }
    if (c->app) net_event(c->owner); else if (n) { kill(c, 1); return; }   // program już zamknął, a klient dalej pisze
    settle(c);
}

// ---------- DHCP ----------
// state: 0 szuka, 1 prosi, 2 ma adres
static u32 dhcp_state, dhcp_id, dhcp_ip, dhcp_server;
static u64 dhcp_next, dhcp_wait = 1000;
static void dhcp_send(void) {
    static const u8 all[6] = { 255, 255, 255, 255, 255, 255 };
    u8 *u = frame + 34, *b = u + 8;
    for (u32 i = 0; i < 8 + 300; i++) u[i] = 0;
    b[0] = 1; b[1] = 1; b[2] = 6; put32(b + 4, dhcp_id);
    if (dhcp_state == 2) put32(b + 12, my_ip); else b[10] = 0x80;
    memcpy(b + 28, my_mac, 6); put32(b + 236, 0x63825363);
    u8 *o = b + 240;
    *o++ = 53; *o++ = 1; *o++ = dhcp_state ? 3 : 1;
    if (dhcp_state == 1) { *o++ = 50; *o++ = 4; put32(o, dhcp_ip); o += 4; *o++ = 54; *o++ = 4; put32(o, dhcp_server); o += 4; }
    *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 51; *o = 255;
    put16(u, 68); put16(u + 2, 67); put16(u + 4, 308);
    send_ip(all, my_ip, 0xffffffff, 17, 308);
}
static void dhcp_reply(const u8 *b, u32 n) {
    if (n < 244 || b[0] != 2 || get32(b + 4) != dhcp_id || memcmp(b + 28, my_mac, 6) || get32(b + 236) != 0x63825363) return;
    u32 kind = 0, server = 0, lease = 3600, ip = get32(b + 16), net = 0, way = 0, names[2] = { 0, 0 };
    for (u32 i = 240; i < n && b[i] != 255;) {
        if (b[i] == 0) { i++; continue; }
        if (i + 2 > n || i + 2 + b[i + 1] > n) return;
        const u8 *v = b + i + 2; u32 size = b[i + 1];
        if (b[i] == 53 && size == 1) kind = v[0];
        if (b[i] == 54 && size == 4) server = get32(v);
        if (b[i] == 51 && size == 4) lease = get32(v);
        if (b[i] == 1 && size == 4) net = get32(v);
        if (b[i] == 3 && size >= 4) way = get32(v);
        if (b[i] == 6 && size >= 4) { names[0] = get32(v); names[1] = size >= 8 ? get32(v + 4) : names[0]; }
        i += 2 + size;
    }
    if (kind == 2 && dhcp_state == 0 && ip && ip >> 28 < 14 && ip >> 24 != 127) { dhcp_ip = ip; dhcp_server = server; dhcp_state = 1; dhcp_wait = 1000; dhcp_send(); dhcp_next = now_ms() + dhcp_wait; }
    else if (kind == 5 && dhcp_state && ip == dhcp_ip) {
        if (my_ip != ip) { my_ip = ip; net_address(ip); }
        mask = net; gateway = way; resolvers[0] = names[0]; resolvers[1] = names[1];
        dhcp_state = 2; dhcp_wait = 1000;
        dhcp_next = now_ms() + (u64)most(60, lease / 2) * 1000;
    } else if (kind == 6 && dhcp_state) { dhcp_state = 0; dhcp_next = now_ms() + 1000; }
}

// ---------- połączenia, które otwiera program ----------
// Komputery w sieci lokalnej: adres IP i adres karty. Liczy się tylko odpowiedź na własne pytanie, najdłużej przez minutę.
typedef struct { u32 ip; u8 mac[6], known; u64 at; } Neighbour;
static Neighbour neighbours[8];
static void send_arp(const u8 *mac, const u8 *whose, u32 kind, u32 ip) {
    u8 *a = frame + 14;
    memcpy(frame, mac, 6); memcpy(frame + 6, my_mac, 6); put16(frame + 12, 0x0806);
    put32(a, 0x00010800); put32(a + 4, 0x06040000 | kind); memcpy(a + 8, my_mac, 6); put32(a + 14, my_ip); memcpy(a + 18, whose, 6); put32(a + 24, ip);
    hw_send(frame, 42);
}
// Karta, do której trzeba wysłać pakiet na ten adres: komputer w tej samej sieci albo brama. 0: trzeba poczekać na odpowiedź.
static const u8 *route(u32 ip) {
    static const u8 all[6] = { 255, 255, 255, 255, 255, 255 }, nobody[6];
    u32 to = (ip ^ my_ip) & mask || !mask ? gateway : ip;
    u64 now = now_ms();
    Neighbour *n = 0, *old = neighbours;
    for (int i = 0; i < 8; i++) { if (neighbours[i].ip == to) n = &neighbours[i]; if (neighbours[i].at < old->at) old = &neighbours[i]; }
    if (!to) return 0;
    if (n && n->known && now - n->at < 60000) return n->mac;
    if (!n || n->known || now - n->at >= 1000) { n = n ? n : old; *n = (Neighbour){ .ip = to, .at = now }; send_arp(all, nobody, 1, to); }
    return 0;
}
static void go_on(void) { for (int i = 0; i < CONNS; i++) if (conns[i].used && conns[i].opening) conns[i].timer = 0; }
static void arp_reply(const u8 *a) {
    for (int i = 0; i < 8; i++) {
        Neighbour *n = &neighbours[i];
        if (n->ip != get32(a + 14) || n->known || a[8] & 1) continue;
        memcpy(n->mac, a + 8, 6); n->known = 1; n->at = now_ms();
        go_on();
    }
}

static int usable(u32 ip) { return ip && ip >> 28 < 14 && ip >> 24 != 127 && ip != my_ip; }
// Nazwa jako pytanie DNS o adres IPv4. Zwraca długość albo 0, gdy to nie jest nazwa. Na końcu nazwy nie ma samych cyfr, bo to byłby zły adres.
static u32 question(const char *name, u8 *to) {
    u32 n = 1, part = 0, letters = 0;
    for (;; name++) {
        if (*name && *name != '.') { if (n == 254 || n - part == 64) return 0; letters |= *name < '0' || *name > '9'; to[n++] = (u8)*name; continue; }
        if (n == part + 1 || (!*name && !letters)) return 0;
        to[part] = (u8)(n - part - 1);
        part = n++;
        if (!*name) break;
        letters = 0;
    }
    to[part] = 0;
    put16(to + n, 1); put16(to + n + 2, 1);
    return n + 4;
}
// Nazwa serwera leży w miejscu na dane, bo program może pisać dopiero po połączeniu.
static void ask_name(Conn *c, u32 server, const u8 *mac) {
    u8 *u = frame + 34, *d = u + 8;
    for (u32 i = 0; i < 20; i++) u[i] = 0;
    put16(d, c->ask >> 16); d[2] = 1; d[5] = 1;
    u32 n = 20 + question((const char *)tx(c), d + 12);
    put16(u, c->ask & 0xffff); put16(u + 2, 53); put16(u + 4, n);
    send_ip(mac, my_ip, server, 17, n);
}
#define REFUSED 1
#define SILENT 2
#define NO_NAME 3
static void fail(Conn *c, u32 why) { c->why = (u8)why; kill(c, 0); }
static void dns_reply(u32 from, const u8 *u, u32 n) {
    static u8 asked[260];
    const u8 *d = u + 8;
    n -= 8;
    Conn *c = 0;
    for (int i = 0; i < CONNS; i++) if (conns[i].used && !conns[i].dead && conns[i].opening == 1 && conns[i].ask == (get16(d) << 16 | get16(u + 2))) c = &conns[i];
    if (!c || (from != resolvers[0] && from != resolvers[1]) || !(d[2] & 128) || get16(d + 4) != 1) return;
    u32 i = question((const char *)tx(c), asked);
    if (i > n - 12 || memcmp(d + 12, asked, i)) return;
    if (d[3] & 15 && (d[3] & 15) != 3) return;      // ten serwer nie umie odpowiedzieć, a następne pytanie idzie do drugiego
    i += 12;
    for (u32 left = get16(d + 6); left; left--) {
        while (i < n && d[i] && d[i] < 64) i += d[i] + 1u;
        if (i >= n) return;
        i += d[i] ? 2 : 1;
        if (i + 10 > n || i + 10 + get16(d + i + 8) > n) return;
        if (get16(d + i) == 1 && get16(d + i + 2) == 1 && get16(d + i + 8) == 4 && usable(get32(d + i + 10))) {
            c->rip = get32(d + i + 10); c->opening = 2; c->rto = 1000; c->timer = 0;
            return;
        }
        i += 10 + get16(d + i + 8);
    }
    fail(c, NO_NAME);
}
// Następny krok łączenia. Całość trwa najwyżej 9 s, czyli krócej, niż program czeka na odpowiedź.
static void reach(Conn *c) {
    u64 now = now_ms();
    if (now - c->last > 9000) { fail(c, SILENT); return; }
    u32 to = c->opening == 2 ? c->rip : resolvers[c->tries & 1];
    const u8 *mac = my_ip && to ? route(to) : 0;
    if (!mac) { c->timer = now + 100; return; }
    if (c->opening == 1) { c->tries++; ask_name(c, to, mac); }
    else {
        memcpy(c->mac, mac, 6);
        my_options(1);
        send_tcp(mac, c->rip, c->port, c->rport, c->una - 1, 0, SYN, RX, 28, 0);
    }
    c->timer = now + c->rto < c->last + 9001 ? now + c->rto : c->last + 9001;
    c->rto *= 2;
}
static void opened(Conn *c, const u8 *t, u32 head) {
    u32 flags = t[13], mss, scale;
    if (c->opening != 2 || !(flags & ACK) || get32(t + 8) != c->una) return;
    if (flags & RST) { fail(c, REFUSED); return; }
    if (!(flags & SYN) || !options(t, head, &mss, &scale)) return;
    c->opening = 0; c->timer = 0; c->tries = 0; c->rto = 1000; c->last = now_ms();
    c->rcv = get32(t + 4) + 1; c->wl1 = c->rcv; c->wnd = get16(t + 14);
    c->ws = (u8)(scale == 15 ? 0 : scale); c->mss = most(64, least(mss, largest)); c->cwnd = 10 * c->mss;
    c->need_ack = 1;
    net_event(c->owner);
}

// ---------- odbiór ----------
void net_frame(const u8 *f, u32 n) {
    if (n < 42 || n > 1514) return;
    const u8 *mac = f + 6, *p = f + 14;
    if (mac[0] & 1 || (memcmp(f, my_mac, 6) && !(f[0] & f[1] & f[2] & f[3] & f[4] & f[5] & (f[0] == 255)))) return;
    if (get16(f + 12) == 0x0806) {
        if (!my_ip || get32(p) != 0x00010800 || get32(p + 24) != my_ip) return;
        if (get32(p + 4) == 0x06040001) send_arp(mac, mac, 2, get32(p + 14));
        if (get32(p + 4) == 0x06040002 && !(f[0] & 1)) arp_reply(p);
        return;
    }
    if (get16(f + 12) != 0x0800 || p[0] >> 4 != 4) return;
    u32 head = (p[0] & 15) * 4, size = get16(p + 2), from = get32(p + 12), to = get32(p + 16);
    if (head < 20 || size < head + 8 || size > n - 14 || get16(p + 6) & 0x3fff || fold(sum(p, head, 0))) return;
    const u8 *t = p + head;
    size -= head;
    if (p[9] == 17 && get16(t) == 67 && get16(t + 2) == 68) { u32 k = get16(t + 4); if (k >= 8 && k <= size) dhcp_reply(t + 8, k - 8); return; }
    if (!my_ip || to != my_ip || from == my_ip || !from || from >> 28 >= 14 || from >> 24 == 127 || f[0] & 1) return;
    if (p[9] == 1 && t[0] == 8 && t[1] == 0 && !fold(sum(t, size, 0))) {
        u8 *o = frame + 34;
        memcpy(o, t, size); o[0] = 0; put16(o + 2, 0); put16(o + 2, fold(sum(o, size, 0)));
        send_ip(mac, my_ip, from, 1, size);
        return;
    }
    u32 s = (from >> 16) + (from & 0xffff) + (to >> 16) + (to & 0xffff) + p[9];
    if (p[9] == 17 && get16(t) == 53) {
        u32 k = get16(t + 4);
        if (k >= 20 && k <= size && (!get16(t + 6) || !fold(sum(t, k, s + k)))) dns_reply(from, t, k);
        return;
    }
    if (p[9] != 6 || size < 20) return;
    u32 h = (t[12] >> 4) * 4u;
    s += size;
    if (h < 20 || h > size || fold(sum(t, size, s))) return;
    u32 flags = t[13] & 63, rport = get16(t), port = get16(t + 2);
    Conn *c = 0;
    for (int i = 0; i < CONNS; i++) if (conns[i].used && !conns[i].dead && conns[i].rip == from && conns[i].rport == rport && conns[i].port == port) c = &conns[i];
    if (!c && rport && listener(port)) {
        if ((flags & (SYN | ACK | RST | FIN)) == SYN) { answer_syn(mac, from, t, h); return; }
        if ((flags & (SYN | ACK | RST)) == ACK) c = open_conn(mac, from, t);
        if (c == (Conn *)-1) return;
        // Połączenie sprzed restartu: klient ma się dowiedzieć, że już go nie ma.
        if (!c && flags & ACK && !(flags & RST)) send_tcp(mac, from, port, rport, get32(t + 8), 0, RST, 0, 20, 0);
    }
    if (c && c->opening) opened(c, t, h);
    else if (c) segment(c, t, h, size - h);
}

void net_tick(void) {
    u64 now = now_ms();
    if (buffers && now >= dhcp_next) {
        if (dhcp_state == 1 && dhcp_wait > 4000) dhcp_state = 0;
        if (dhcp_state == 0) dhcp_id = hw_random();
        dhcp_send();
        dhcp_next = now + dhcp_wait;
        if (dhcp_wait < 32000) dhcp_wait *= 2;
    }
    for (Conn *c = conns; c < conns + CONNS; c++) {
        if (!c->used || c->dead) continue;
        if (c->opening) continue;
        if (!c->app && now - c->closed > 60000) { kill(c, c->fin != 3); continue; }
        if (c->app && now - c->last > 300000) { kill(c, 1); continue; }
        // Po minucie ciszy pyta, czy klient jeszcze jest.
        if (c->una == c->max && now - c->last > 60000 && now >= c->probe) { c->probe = now + 15000; send_tcp(c->mac, c->rip, c->port, c->rport, c->una - 1, c->rcv, ACK, RX - c->rx_n, 20, 0); }
        if (!c->timer && !c->wnd && c->tx_n) c->timer = now + c->rto;
        if (!c->timer || now < c->timer) continue;
        c->rto = least(60000, c->rto * 2);
        c->timer = now + c->rto;
        c->rtt_on = 0;
        if (!c->wnd && c->tx_n) {   // klient nie ma miejsca: jeden bajt na próbę
            if (emit(c, c->una, 1, 0) && before(c->max, c->una + 1)) c->nxt = c->max = c->una + 1;
            continue;
        }
        if (++c->tries > 8) { kill(c, 1); continue; }
        c->slow = most((c->max - c->una) / 2, 2 * c->mss); c->cwnd = c->mss;
        c->recovering = 0; c->dup = 0; c->nxt = c->una;
        output(c);
    }
}
void net_flush(void) {
    for (Conn *c = conns; c < conns + CONNS; c++) {
        if (!c->used || c->dead) continue;
        if (c->opening) { if (now_ms() >= c->timer) reach(c); continue; }
        if (c->tx_n || c->fin) output(c);
        if (c->need_ack) emit(c, c->nxt, 0, 0);
    }
}

// ---------- dla programów ----------
void net_start(const u8 *mac, u32 mtu, void *memory) {
    if (mtu >= 576 && mtu < 1500) largest = mtu - 40;
    memcpy(my_mac, mac, 6);
    for (int i = 0; i < 4; i++) ((u32 *)secret)[i] = hw_random();
    buffers = memory;
}
int net_listen(int owner, u32 port) {
    if (!port || port > 65535 || listener(port)) return 0;
    Listener *l = listener(0);
    if (!l) return 0;
    *l = (Listener){ owner, port };
    return 1;
}
// Adres zapisany liczbami, np. 10.0.0.5, albo 0, gdy to nazwa.
static u32 numbers(const char *s) {
    u32 ip = 0;
    for (int i = 0; i < 4; i++) {
        u32 v = 0, n = 0;
        for (; *s >= '0' && *s <= '9' && n < 4; s++, n++) v = v * 10 + (u32)(*s - '0');
        if (!n || v > 255 || *s != (i < 3 ? '.' : 0)) return 0;
        ip = ip << 8 | v; s++;
    }
    return ip;
}
#define MOST_OUT 32     // tyle połączeń może naraz otworzyć jeden program, żeby zostało miejsce na klientów
int net_connect(int owner, const char *name, u32 port) {
    u8 probe[260];
    u32 ip = numbers(name), count = 0, from = 0;
    for (int i = 0; i < CONNS; i++) count += conns[i].used && conns[i].out && conns[i].owner == owner;
    if (!port || port > 65535 || (ip ? !usable(ip) : !question(name, probe)) || count >= MOST_OUT) return -1;
    Conn *c = place();
    if (!c) return -1;
    while (!from) {
        from = 49152 + hw_random() % 16384;
        for (int i = 0; i < CONNS; i++) if (conns[i].used && conns[i].port == from) from = 0;
        if (listener(from)) from = 0;
    }
    u32 first = hw_random();
    *c = (Conn){ .used = 1, .app = 1, .accepted = 1, .out = 1, .opening = ip ? 2 : 1, .rip = ip, .una = first, .nxt = first, .max = first, .slow = TX,
        .rto = 1000, .port = from, .rport = port, .owner = owner, .last = now_ms(), .ask = hw_random() << 16 | (1024 + hw_random() % 48128) };
    if (!ip) memcpy(tx(c), name, strlen(name) + 1);
    return (int)(c - conns);
}
static Conn *mine(int owner, u32 c) { return c < CONNS && conns[c].used && conns[c].app && conns[c].accepted && conns[c].owner == owner ? &conns[c] : 0; }
int net_accept(int owner, u32 port, u32 *ip) {
    for (int i = 0; i < CONNS; i++) {
        Conn *c = &conns[i];
        if (!c->used || c->accepted || c->owner != owner || c->port != port) continue;
        if (c->dead) { c->used = 0; continue; }
        c->accepted = 1; *ip = c->rip;
        return i;
    }
    return -1;
}
i64 net_read(int owner, u32 i, u8 *to, u64 n, int peek) {
    Conn *c = mine(owner, i);
    if (!c) return -2;
    if (!c->rx_n) return c->dead ? -2 : c->peer_fin ? 0 : -1;
    u32 k = n < c->rx_n ? (u32)n : c->rx_n, first = least(k, RX - c->rx_at);
    memcpy(to, rx(c) + c->rx_at, first); memcpy(to + first, rx(c), k - first);
    if (peek) return k;
    if (RX - c->rx_n < RX / 4 && RX - c->rx_n + k >= RX / 4) c->need_ack = 1;   // klient czekał, aż zrobi się miejsce
    c->rx_at = (c->rx_at + k) % RX; c->rx_n -= k;
    return k;
}
i64 net_write(int owner, u32 i, const u8 *from, u64 n) {
    Conn *c = mine(owner, i);
    if (!c || c->dead || c->fin) return -2;
    if (c->opening) return -1;
    u32 room = TX - c->tx_n, k = n < room ? (u32)n : room, at = (c->tx_at + c->tx_n) % TX, first = least(k, TX - at);
    if (n && !k) return -1;
    memcpy(tx(c) + at, from, first); memcpy(tx(c), from + first, k - first);
    c->tx_n += k;
    return k;
}
void net_close(int owner, u32 i, int all) {
    Conn *c = mine(owner, i);
    if (!c) return;
    if (!c->fin) c->fin = 1;
    if (!all) return;
    c->app = 0; c->closed = now_ms();
    if (c->dead) c->used = 0;
    else if (c->rx_n || c->opening) kill(c, 1);   // nieprzeczytane dane: klient nie może myśleć, że doszły
    else settle(c);
}
u8 net_state(int owner, u32 i) {
    Conn *c = mine(owner, i);
    if (!c) return 0;
    if (c->dead) return (u8)(15 | c->why << 4);
    if (c->opening) return 0;
    return (u8)((c->rx_n || c->peer_fin) | (TX - c->tx_n >= TX / 4) << 1 | (c->peer_fin && !c->rx_n) << 2);
}
void net_drop(int owner) {
    for (int i = 0; i < 8; i++) if (listeners[i].port && listeners[i].owner == owner) listeners[i].port = 0;
    for (int i = 0; i < CONNS; i++) if (conns[i].used && conns[i].app && conns[i].owner == owner) { conns[i].app = 0; if (conns[i].dead) conns[i].used = 0; else kill(&conns[i], 1); }
}
