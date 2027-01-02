// TLS dla programu, który ma Tcp z ca. Program z Sowy na Macu woła Secure Transport, więc te same funkcje ma tutaj.
// Samo szyfrowanie robi drugi program, tls/ w Sowie, w osobnej pamięci. Tu są tylko pytania do niego i odpowiedzi: patrz tls/docs/tls.md.
#include "library.h"
#define AGAIN (-9803)
#define CLOSED (-9805)
#define ASKS (-9841)
#define FAILED (-9806)
#define CHUNK 8192u
#define MOST 0x100000u   // tyle odszyfrowanych danych może czekać na program

extern u64 call(u64 what, u64 a, u64 b, u64 c, u64 d, u64 *second);
__attribute__((noreturn)) void give_up(const char *s);   // wypisuje powód i kończy program z błędem
void *malloc(u64 n);
void *realloc(void *p, u64 n);
void free(void *p);
int helper;   // 1: to jest ten drugi program, więc jego wejście i wyjście to rura

// ---------- rura ----------
// Program od TLS czeka na pytanie, ile trzeba. Drugi czeka na odpowiedź do 10 s, a zwykle przychodzi w kilka milisekund.
static int pipe_wait(u64 *end) {
    u64 left = ~0UL, now, unix_time;
    if (!helper) {
        sys_time(&now, &unix_time);
        if (!*end) *end = now + 10000000000UL;
        if (now >= *end) return 0;
        left = *end - now;
    }
    call(11, left, 0, 0, 0, 0);
    return 1;
}
// 0: drugiego programu już nie ma albo nie odpowiada.
int pipe_put(const u8 *b, u64 n) {
    u64 end = 0;
    while (n) {
        i64 k = (i64)call(18, (u64)b, n, 0, 0, 0);
        if (k < 0) return 0;
        if (!k && !pipe_wait(&end)) return 0;
        b += k; n -= (u64)k;
    }
    return 1;
}
i64 pipe_get(u8 *b, u64 n) {
    u64 end = 0;
    for (;;) {
        i64 k = n ? (i64)call(19, (u64)b, n, 0, 0, 0) : 0;
        if (k || !n) return k < 0 ? 0 : k;
        if (!pipe_wait(&end)) return 0;
    }
}

// ---------- obiekty systemu ----------
// Każdy to znacznik rodzaju i bajty. SESSION ma jeszcze stan połączenia, a TRUST wskazuje swoją sesję.
enum { SESSION = 0x50a5, TRUST, BYTES };
typedef int Take(void *wire, u8 *to, u64 *n);
typedef int Give(void *wire, const u8 *from, u64 *n);
enum { NEW, TRUSTED, SHAKING, READY, ENDED, BROKEN };
typedef struct Object {
    u32 kind; u64 n; u8 *b;
    struct Object *session;
    u32 state, id; Take *take; Give *give; void *wire; char host[254];
    u64 at;            // n bajtów w b od miejsca at czeka na program
    int known;         // 1: drugi program pamięta to połączenie
    u8 *anchors; u64 anchors_n;
} Object;
#define STOPPED "program od TLS nie odpowiada\n"
#define WRONG "program od TLS źle odpowiada\n"
static char why[200];   // ostatni błąd, dla SecCopyErrorMessageString

static Object *object(u32 kind, const void *b, u64 n) {
    Object *o = malloc(sizeof *o);
    if (!o) return 0;
    memset(o, 0, sizeof *o);
    o->kind = kind;
    if (!(o->b = malloc(n + 1))) { free(o); return 0; }
    memcpy(o->b, b, n);
    o->b[n] = 0;
    o->n = n;
    return o;
}
static Object *is(Object *o, u32 kind) { return o && o->kind == kind ? o : 0; }

// ---------- rozmowa z drugim programem ----------
static int put_text(const char *s) { return pipe_put((const u8 *)s, strlen(s)); }
static int put_hex(const u8 *b, u64 n) {
    u8 out[256];
    for (u64 k; n; b += k, n -= k) {
        k = n < 128 ? n : 128;
        for (u64 i = 0; i < k; i++) { out[2 * i] = (u8)"0123456789abcdef"[b[i] >> 4]; out[2 * i + 1] = (u8)"0123456789abcdef"[b[i] & 15]; }
        if (!pipe_put(out, 2 * k)) return 0;
    }
    return 1;
}
static int put_start(const char *what, u32 id) {
    char s[32];
    u64 n = strlen(what), at = sizeof s - 1;
    s[at] = 0;
    s[--at] = ' ';
    do s[--at] = (char)('0' + id % 10); while (id /= 10);
    s[--at] = ' ';
    at -= n;
    memcpy(s + at, what, n);
    return put_text(s + at);
}
static int broken(Object *s, const char *text) {
    u64 n = strlen(text);
    if (n >= sizeof why) n = sizeof why - 1;
    memcpy(why, text, n);
    why[n] = 0;
    s->state = BROKEN;
    return FAILED;
}
static const char *number(const char *s, u64 *out) {
    *out = 0;
    if (*s < '0' || *s > '9') return 0;
    for (; *s >= '0' && *s <= '9'; s++) if ((*out = *out * 10 + (u64)(*s - '0')) > MOST) return 0;
    return *s == ' ' ? s + 1 : *s ? 0 : s;
}
// Odpowiedź sprawdzamy tak, jakby drugi program był zepsuty, bo właśnie po to jest osobno.
// Po złej nie wiadomo, gdzie zaczyna się następna, więc kończymy, a jądro uruchamia oba programy od nowa.
static int answer(Object *s) {
    static u8 block[4096];
    char head[256];
    u64 n = 0, state, send, data;
    for (;;) {
        if (pipe_get((u8 *)head + n, 1) != 1) give_up(STOPPED);
        if (head[n] == '\n') break;
        if (++n == sizeof head) give_up(WRONG);
    }
    head[n] = 0;
    const char *at = number(head, &state);
    at = at ? number(at, &send) : 0;
    at = at ? number(at, &data) : 0;
    if (!at || state > 3 || data > MOST - s->n) give_up(WRONG);
    s->known = state != 3;
    // Gdy sieć nie bierze, odpowiedź i tak trzeba przeczytać do końca, bo za nią stanie następna.
    int lost = 0;
    while (send) {
        i64 k = pipe_get(block, send < sizeof block ? send : sizeof block);
        if (k <= 0) give_up(STOPPED);
        u64 given = (u64)k;
        if (!lost && (s->give(s->wire, block, &given) || given != (u64)k)) lost = 1;
        send -= (u64)k;
    }
    if (data) {
        // Przeczytane dane odchodzą, a nowe stają za tymi, które jeszcze czekają.
        u8 *b = malloc(s->n + data);
        if (!b) give_up("brak pamięci na dane z TLS\n");
        memcpy(b, s->b + s->at, s->n);
        free(s->b);
        s->b = b; s->at = 0;
        while (data) {
            i64 k = pipe_get(s->b + s->n, data);
            if (k <= 0) give_up(STOPPED);
            s->n += (u64)k; data -= (u64)k;
        }
    }
    if (state == 3) return broken(s, at);
    if (lost) return broken(s, "nie da się wysłać danych");
    s->state = state == 0 ? SHAKING : state == 1 ? READY : ENDED;
    return 0;
}
static int ask(Object *s, const char *what, const u8 *b, u64 n) {
    if (!put_start(what, s->id) || !put_hex(b, n) || !put_text("\n")) give_up(STOPPED);
    return answer(s);
}
// Bierze z sieci, ile jest, i oddaje drugiemu programowi. AGAIN: nic nie przyszło.
static int feed(Object *s) {
    u8 b[CHUNK];
    u64 n = sizeof b;
    int e = s->take(s->wire, b, &n);
    if (e && e != AGAIN) return e;
    return n ? ask(s, "recv", b, n) : AGAIN;
}

// ---------- Secure Transport ----------
static Object *tls_new(void *a, int side, int type) {
    static u32 last;
    Object *s = object(SESSION, "", 0);
    if (s) s->id = ++last;
    return s;
}
static int tls_io(Object *s, Take *take, Give *give) { s->take = take; s->give = give; return 0; }
static int tls_wire(Object *s, void *wire) { s->wire = wire; return 0; }
static int tls_host(Object *s, const u8 *name, u64 n) {
    if (!n || n >= sizeof s->host) return broken(s, "zła nazwa serwera");
    // Nazwa stoi w wierszu pytania, więc nie może go rozciąć.
    for (u64 i = 0; i < n; i++) if (name[i] <= ' ' || name[i] > '~') return broken(s, "zła nazwa serwera");
    memcpy(s->host, name, n);
    return 0;
}
static int tls_zero(void) { return 0; }
// Program najpierw podaje certyfikaty, którym ufa, a dopiero potem zaczyna się rozmowa. Certyfikat serwera sprawdza sotls,
// więc 0, czyli gotowe, jest dopiero wtedy, gdy certyfikat i nazwa się zgadzają.
static int tls_shake(Object *s) {
    if (s->state == NEW) return ASKS;
    if (s->state == TRUSTED) {
        if (!put_start("open", s->id) || !put_text(s->host) || !put_text(" ") || !pipe_put(s->anchors, s->anchors_n) || !put_text("\n")) give_up(STOPPED);
        int e = answer(s);
        if (e) return e;
    }
    while (s->state == SHAKING) { int e = feed(s); if (e) return e; }
    return s->state == READY || (s->state == ENDED && s->n) ? 0 : s->state == ENDED ? broken(s, "serwer zakończył połączenie") : FAILED;
}
static int tls_write(Object *s, const u8 *b, u64 n, u64 *done) {
    *done = 0;
    if (s->state != READY) return s->state == BROKEN ? FAILED : CLOSED;
    if (n > CHUNK) n = CHUNK;
    int e = ask(s, "send", b, n);
    if (!e) *done = n;
    return e;
}
static int tls_read(Object *s, u8 *b, u64 n, u64 *done) {
    *done = 0;
    while (!s->n) {
        if (s->state != READY) return s->state == ENDED ? CLOSED : FAILED;
        int e = feed(s);
        if (e) return e;
    }
    if (n > s->n) n = s->n;
    memcpy(b, s->b + s->at, n);
    s->at += n; s->n -= n;
    *done = n;
    return 0;
}
static int tls_peer(Object *s, Object **trust) {
    *trust = object(TRUST, "", 0);
    if (!*trust) return broken(s, "brak pamięci");
    (*trust)->session = s;
    return 0;
}
static int tls_anchors(Object *trust, Object *list) {
    if (!is(trust, TRUST) || !is(list, BYTES)) return FAILED;
    Object *s = trust->session;
    free(s->anchors);
    s->anchors = malloc(list->n + 1);
    if (!s->anchors) return broken(s, "brak pamięci");
    memcpy(s->anchors, list->b, list->n);
    s->anchors_n = list->n;
    return 0;
}
static u8 tls_trusted(Object *trust, Object **error) {
    Object *s = trust->session;
    if (s->anchors_n && s->state == NEW) { s->state = TRUSTED; return 1; }
    static const char no[] = "soos nie ma listy urzędów certyfikacji, wpisz ca w sowa.toml";
    if (error) *error = object(BYTES, no, sizeof no - 1);
    return 0;
}
static Object *copy(void *a, Object *o) { return is(o, BYTES) && o->n ? object(BYTES, o->b, o->n) : 0; }
static Object *policy(u8 server, Object *name) { return object(BYTES, "", 0); }
static Object *message(int code, void *a) { return object(BYTES, why, strlen(why)); }

// ---------- CoreFoundation ----------
static Object *bytes(void *a, const u8 *b, i64 n) { return n >= 0 ? object(BYTES, b, (u64)n) : 0; }
static Object *string(void *a, const u8 *b, i64 n, u32 code, u8 mark) { return bytes(a, b, n); }
// Lista certyfikatów od razu w takiej postaci, w jakiej pójdzie w pytaniu: szesnastkowo, po przecinku.
static Object *array(void *a, Object **all, i64 count, void *calls) {
    u64 n = 0;
    for (i64 i = 0; i < count; i++) n += 2 * all[i]->n + 1;
    Object *list = object(BYTES, "", 0);
    if (!list) return 0;
    free(list->b);
    if (!(list->b = malloc(n + 1))) { free(list); return 0; }
    for (i64 i = 0; i < count; i++) {
        if (i) list->b[list->n++] = ',';
        for (u64 k = 0; k < all[i]->n; k++) { u8 v = all[i]->b[k]; list->b[list->n++] = (u8)"0123456789abcdef"[v >> 4]; list->b[list->n++] = (u8)"0123456789abcdef"[v & 15]; }
    }
    return list;
}
static Object *describe(Object *error) { return object(BYTES, error->b, error->n); }
static u8 get_text(Object *o, u8 *to, i64 room, u32 code) {
    if (!is(o, BYTES) || room < 1 || o->n >= (u64)room) return 0;
    memcpy(to, o->b, o->n + 1);
    return 1;
}
static void release(Object *o) {
    if (!o) return;
    if (o->known) ask(o, "close", 0, 0);
    o->kind = 0;
    free(o->b); free(o->anchors); free(o);
}

const Symbol security_functions[] = {
    { "SSLCreateContext", tls_new }, { "SSLSetIOFuncs", tls_io }, { "SSLSetConnection", tls_wire }, { "SSLSetPeerDomainName", tls_host },
    { "SSLSetProtocolVersionMin", tls_zero }, { "SSLSetSessionOption", tls_zero }, { "SSLHandshake", tls_shake }, { "SSLWrite", tls_write },
    { "SSLRead", tls_read }, { "SSLCopyPeerTrust", tls_peer }, { "SecPolicyCreateSSL", policy }, { "SecTrustSetPolicies", tls_zero },
    { "SecTrustSetAnchorCertificates", tls_anchors }, { "SecTrustSetAnchorCertificatesOnly", tls_zero }, { "SecTrustEvaluateWithError", tls_trusted },
    { "SecCertificateCreateWithData", copy }, { "SecCopyErrorMessageString", message }, { 0, 0 } };
const Symbol core_functions[] = {
    { "CFDataCreate", bytes }, { "CFStringCreateWithBytes", string }, { "CFArrayCreate", array }, { "CFErrorCopyDescription", describe },
    { "CFStringGetCString", get_text }, { "CFRelease", release }, { 0, 0 } };
