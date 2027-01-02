// Sprawdza na Macu boot/tls.c: udaje drugi program, raz dobry, a raz zepsuty, i kawałkuje rurę losowo. Uruchamia to boot/test.sh.
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tls.c"

static u64 seed = 88172645463325252UL;
static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (u32)(seed >> 16); }
static void bad(const char *text) { printf("tls_fuzz: %s\n", text); exit(1); }

// ---------- drugi program na niby ----------
#define IDS 8
static u8 in[200000], out[200000];
static u64 in_n, out_n, out_at, answers, broken_answers, ends;
static int gone, hangs, spoil;     // spoil: co która odpowiedź jest zepsuta
static u64 time_now = 1;
void sys_time(u64 *ns, u64 *unix_time) { *ns = time_now; *unix_time = 0; }
static struct { u32 id; int alive, ready; } peers[IDS];
static u8 sent[IDS][400000], given[IDS][400000];    // co ma wyjść do serwera, a co do programu
static u64 sent_n[IDS], given_n[IDS];
static jmp_buf over;
static int may_end;
void give_up(const char *s) { if (!may_end) bad(s); ends++; longjmp(over, 1); }

static void reply(int state, u64 send, u64 data, const char *reason, int k) {
    answers++;
    if (spoil && rnd() % (u32)spoil == 0) {
        static const char *wrong[] = { "", "1", "1 2", "4 0 0", "1 -1 0", "1 0 1048577", "99999999999999999999999 0 0", "x 0 0", "1 0 0", "1  0 0", "0x1 0 0" };
        u32 w = rnd() % 14;
        broken_answers++;
        may_end = 1;
        // Urwana w środku bajtów.
        if (w == 12) { out_n += (u64)snprintf((char *)out + out_n, 100, "1 %u %u\nabc", rnd() % 5, 5 + rnd() % 50); gone = 1; return; }
        if (w == 13) { hangs = 1; return; }
        if (w == 11) { memset(out + out_n, '1', 300); out_n += 300; gone = 1; return; }
        out_n += (u64)snprintf((char *)out + out_n, 100, "%s", wrong[w]);
        if (w == 8) { gone = 1; out_n--; return; }   // urwana w połowie
        out[out_n++] = '\n';
        return;
    }
    out_n += (u64)snprintf((char *)out + out_n, 300, "%d %lu %lu%s%s\n", state, send, data, *reason ? " " : "", reason);
    for (u64 i = 0; i < send; i++) { u8 c = (u8)rnd(); out[out_n++] = c; if (k >= 0) sent[k][sent_n[k]++] = c; }
    for (u64 i = 0; i < data; i++) { u8 c = (u8)rnd(); out[out_n++] = c; if (k >= 0) given[k][given_n[k]++] = c; }
}
static void line(char *s) {
    char *what = strtok(s, " "), *id_text = strtok(0, " "), *rest = strtok(0, "");
    if (!what || !id_text) bad("złe pytanie");
    u32 id = (u32)atoi(id_text);
    int k = -1, free_k = -1;
    for (int i = 0; i < IDS; i++) { if (peers[i].alive && peers[i].id == id) k = i; if (!peers[i].alive) free_k = i; }
    if (!strcmp(what, "open")) {
        if (k >= 0) bad("dwa razy to samo połączenie");
        if (free_k < 0) bad("program nie zamyka połączeń");
        if (!rest || strcmp(rest, "db.firma.pl 30820102ff,00")) bad("inne pytanie open");
        k = free_k;
        peers[k].id = id; peers[k].alive = 1; peers[k].ready = 0;
        sent_n[k] = given_n[k] = 0;
        reply(0, 100 + rnd() % 400, 0, "", k);
        return;
    }
    if (k < 0) bad("pytanie o połączenie, którego nie ma");
    if (!strcmp(what, "close")) { peers[k].alive = 0; reply(3, 0, 0, "zamknięte", -1); return; }
    u64 n = rest ? strlen(rest) : 0;
    if (!n || n % 2 || n > 2 * CHUNK || strspn(rest, "0123456789abcdef") != n) bad("złe bajty w pytaniu");
    if (!strcmp(what, "send")) {
        if (!peers[k].ready) bad("dane przed końcem uzgadniania");
        reply(1, n / 2 + 22, rnd() % 4 ? 0 : rnd() % 500, "", k);
        return;
    }
    if (strcmp(what, "recv")) bad("nieznane pytanie");
    u32 luck = rnd() % 40;
    if (luck == 0) { peers[k].alive = 0; reply(3, rnd() % 2 * 7, 0, "ktoś zmienił dane po drodze", k); return; }
    if (luck == 1) { reply(2, 0, peers[k].ready ? rnd() % 50 : 0, "", k); return; }
    if (!peers[k].ready && luck < 20) { reply(0, 0, 0, "", k); return; }
    int first = !peers[k].ready;
    peers[k].ready = 1;
    reply(1, first ? 74 : 0, rnd() % 3 ? rnd() % 9000 : 0, "", k);
}
u64 call(u64 what, u64 a, u64 b, u64 c, u64 d, u64 *second) {
    if (what == 11) { if (a > 10000000000UL) bad("czeka bez końca"); time_now += hangs ? a : a < 1000 ? a : 1000; return 0; }
    if (gone && what == 18) return (u64)-1;
    if (rnd() % 5 == 0) return 0;      // rura pełna albo pusta, więc program ma spróbować później
    u64 n = 1 + rnd() % (rnd() % 2 ? 7 : 5000);
    if (n > b) n = b;
    if (what == 18) {
        memcpy(in + in_n, (void *)a, n);
        in_n += n;
        u8 *end = memchr(in, '\n', in_n);
        if (!end) return n;
        if (end != in + in_n - 1) bad("drugie pytanie przed odpowiedzią");
        *end = 0;
        in_n = 0;
        if (out_at != out_n) bad("program nie przeczytał odpowiedzi do końca");
        out_at = out_n = 0;
        line((char *)in);
        return n;
    }
    if (out_at == out_n) { if (gone) return (u64)-1; if (hangs) return 0; bad("program czyta, a nikt nie odpowiada"); }
    if (n > out_n - out_at) n = out_n - out_at;
    memcpy((void *)a, out + out_at, n);
    out_at += n;
    return n;
}

// ---------- sieć na niby ----------
typedef struct { u8 b[400000]; u64 n, room; int shut; } Net;
static int take(void *wire, u8 *to, u64 *n) {
    Net *w = wire;
    if (w->shut) { *n = 0; return CLOSED; }
    if (rnd() % 3 == 0) { *n = 0; return AGAIN; }
    u64 k = 1 + rnd() % 4000;
    if (k > *n) k = *n;
    memset(to, (int)rnd(), k);
    int full = k == *n;
    *n = k;
    return full ? 0 : AGAIN;
}
static int give(void *wire, const u8 *b, u64 *n) {
    Net *w = wire;
    if (w->n + *n > w->room) return CLOSED;
    memcpy(w->b + w->n, b, *n);
    w->n += *n;
    return 0;
}

static u64 closed_sessions, lost_sessions, read_bytes;
// Od początku do końca to, co robi program z Sowy: patrz mac_tls w kompilatorze.
static void session(Net *net) {
    static u8 got[400000];
    u64 got_n = 0, done;
    static const u8 der1[] = { 0x30, 0x82, 1, 2, 0xff }, der2[] = { 0 };
    memset(net, 0, sizeof *net);
    net->room = rnd() % 10 ? sizeof net->b : rnd() % 3000;
    Object *s = tls_new(0, 1, 0);
    tls_io(s, take, give); tls_wire(s, net);
    if (tls_host(s, (const u8 *)"db.firma.pl", 11)) bad("nie przyjął nazwy");
    if (tls_shake(s) != ASKS || tls_shake(s) != ASKS) bad("zaczyna bez zaufanych certyfikatów");
    Object *trust, *error = 0, *all[2];
    tls_peer(s, &trust);
    if (rnd() % 20 == 0) {
        if (tls_trusted(trust, &error) || !error || tls_shake(s) != ASKS) bad("ufa bez listy certyfikatów");
        release(error); release(trust); release(s);
        return;
    }
    all[0] = bytes(0, der1, sizeof der1); all[1] = bytes(0, der2, sizeof der2);
    Object *list = array(0, all, 2, 0);
    if (tls_anchors(trust, list) || !tls_trusted(trust, &error)) bad("nie przyjął certyfikatów");
    release(list); release(all[0]); release(all[1]); release(trust);
    int k = -1, e;
    while ((e = tls_shake(s)) == AGAIN) if (rnd() % 30 == 0) net->shut = 1;
    for (int i = 0; i < IDS; i++) if (peers[i].id == s->id) k = i;
    if (e == FAILED ? s->state != BROKEN : e && !net->shut) bad("uzgadnianie kończy się bez powodu");
    int ok = e == 0;
    for (int i = rnd() % 30; ok && i; i--) {
        if (rnd() % 2) {
            u8 b[12000];
            u64 n = 1 + rnd() % sizeof b;
            memset(b, (int)rnd(), n);
            if ((e = tls_write(s, b, n, &done))) { if (done) bad("błąd i zapisane dane naraz"); break; }
            if (!done || done > n) bad("zła liczba zapisanych bajtów");
        } else {
            u64 most = 1 + rnd() % 6000;
            if (got_n + most > sizeof got) break;
            e = tls_read(s, got + got_n, most, &done);
            got_n += done;
            if (e && e != AGAIN) break;
            if (rnd() % 60 == 0) net->shut = 1;
        }
    }
    if (k >= 0 && s->state != BROKEN && (sent_n[k] != net->n || memcmp(sent[k], net->b, net->n))) bad("do sieci poszło co innego");
    if (k >= 0 && (got_n > given_n[k] || memcmp(got, given[k], got_n))) bad("program dostał co innego");
    if (ok && s->state == SHAKING) bad("gotowe przed końcem uzgadniania");
    read_bytes += got_n;
    if (s->state == BROKEN) { lost_sessions++; Object *m = message(0, 0); if (!m->n) bad("nie ma powodu"); release(m); }
    else closed_sessions++;
    release(s);
}
int main(void) {
    static Net net;
    for (volatile int i = 0; i < 20000; i++) {
        spoil = i % 4 == 3 ? 20 : 0;
        if (!setjmp(over)) session(&net);
        if (ends != broken_answers) bad("zepsuta odpowiedź przeszła");
        // Zepsuty drugi program kończy oba, więc następna runda zaczyna od zera.
        if (may_end) { gone = hangs = may_end = 0; in_n = out_n = out_at = 0; memset(peers, 0, sizeof peers); }
    }
    for (int i = 0; i < IDS; i++) if (peers[i].alive) bad("drugi program pamięta zamknięte połączenie");
    printf("tls: %lu odpowiedzi, %lu połączeń do końca, %lu przerwanych, %lu bajtów, %lu zepsutych odpowiedzi\n", answers, closed_sessions, lost_sessions, read_bytes, broken_answers);
}
