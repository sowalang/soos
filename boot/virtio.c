// Urządzenia virtio na szynie PCI: konsola, losowość, dysk i sieć. Takie same ma KVM, QEMU i maszyny Apple.
// Wszystkie są odpytywane, więc nie ma przerwań, które ktoś z sieci mógłby zalać.
#include "hw.h"
#include "uefi.h"

typedef struct { u64 at; u32 size; u16 flags, next; } Piece;
typedef struct { u16 flags, at, ring[]; } Offered;
typedef struct { u16 flags, at; struct { u32 id, size; } ring[]; } Used;
typedef struct { Piece *pieces; volatile Offered *offered; volatile Used *used; u64 bell; u16 size, number, seen, offered_at; int waiting; } Queue;
typedef struct { u64 common, config, notify; u32 step, function; } Device;
#define ROOM 2048

static inline u8 in8(u64 a) { u8 v; __asm__ volatile("ldrb %w0, [%1]" : "=r"(v) : "r"(a)); return v; }
static inline u16 in16(u64 a) { u16 v; __asm__ volatile("ldrh %w0, [%1]" : "=r"(v) : "r"(a)); return v; }
static inline void out8(u64 a, u8 v) { __asm__ volatile("strb %w0, [%1]" : : "r"(v), "r"(a)); }
static inline void out16(u64 a, u16 v) { __asm__ volatile("strh %w0, [%1]" : : "r"(v), "r"(a)); }
static void out64(u64 a, u64 v) { out(a, (u32)v); out(a + 4, (u32)(v >> 32)); }
#define ORDERED __asm__ volatile("dmb osh" : : : "memory")

static u64 buffers = BUFFERS;
static void *give(u64 n) {
    u64 p = buffers;
    buffers += (n + 4095) & ~4095UL;
    if (buffers > BUFFERS + BUFFERS_SIZE) hw_off(72);
    return (void *)p;
}

// ---------- urządzenie i kolejki ----------
static int find_parts(Device *d, u64 f) {
    *d = (Device){ .function = (u32)in16(f + 2) };
    for (u32 c = in8(f + 0x34) & 0xfc, i = 0; c && i < 48; c = in8(f + c + 1) & 0xfc, i++) {
        u8 kind = in8(f + c + 3), bar = in8(f + c + 4);
        if (in8(f + c) != 9 || kind < 1 || kind > 4 || kind == 3 || bar > 5) continue;
        u64 *to = kind == 1 ? &d->common : kind == 2 ? &d->notify : &d->config;
        u32 low = in(f + 0x10 + 4 * bar), size = in(f + c + 12);
        u64 address = low & ~15u;
        if (*to || low & 1 || !size) continue;
        if ((low & 6) == 4) address |= (u64)in(f + 0x14 + 4 * bar) << 32;
        if (!address) continue;
        *to = see(address + in(f + c + 8), size);
        if (kind == 2) d->step = in(f + c + 16);
    }
    // Pamięć urządzenia i DMA włączone, zwykłe przerwania wyłączone.
    out16(f + 4, (u16)((in16(f + 4) | 6 | 1 << 10)));
    return d->common && d->notify;
}
// Zwraca 0, gdy urządzenie nie zna virtio 1.0. Z dodatków bierze tylko te z `want`.
static int wake(Device *d, u32 want, u32 *got) {
    u64 c = d->common;
    out8(c + 20, 0);
    for (u64 end = now_ms() + 1000; in8(c + 20);) if (now_ms() > end) return 0;
    out8(c + 20, 1); out8(c + 20, 3);
    out(c, 1);
    u32 high = in(c + 4) & 3;       // wersja 1.0 i adresy przez IOMMU
    if (!(high & 1)) return 0;
    out(c, 0);
    *got = in(c + 4) & want;
    out(c + 8, 0); out(c + 12, *got);
    out(c + 8, 1); out(c + 12, high);
    out8(c + 20, 11);
    return in8(c + 20) & 8;
}
static int make_queue(Device *d, u16 number, u16 want, Queue *q) {
    u64 c = d->common;
    out16(c + 22, number);
    u16 size = in16(c + 24);
    if (!size) return 0;
    while (size > want) size /= 2;
    *q = (Queue){ give(16UL * size), give(6 + 2UL * size), give(6 + 8UL * size), d->notify + (u64)in16(c + 30) * d->step, size, number, 0, 0, 0 };
    out16(c + 24, size); out16(c + 26, 0xffff);
    out64(c + 32, (u64)q->pieces + offset);
    out64(c + 40, (u64)q->offered + offset);
    out64(c + 48, (u64)q->used + offset);
    q->offered->flags = 1;
    out16(c + 28, 1);
    return 1;
}
static void offer(Queue *q, u16 piece) {
    q->offered->ring[q->offered_at % q->size] = piece;
    ORDERED;
    q->offered->at = ++q->offered_at;
    q->waiting = 1;
}
static void ring(Queue *q) { if (!q->waiting) return; q->waiting = 0; ORDERED; out16(q->bell, q->number); }
// Kawałek, który urządzenie już oddało, albo -1.
static int done(Queue *q, u32 *size) {
    if (!q->pieces || q->used->at == q->seen) return -1;
    ORDERED;
    u32 id = q->used->ring[q->seen % q->size].id;
    *size = q->used->ring[q->seen++ % q->size].size;
    return id < q->size ? (int)id : -1;
}
static int wait_for(Queue *q, u64 ms, u32 *size) {
    ring(q);
    for (u64 end = now_ms() + ms;;) { int k = done(q, size); if (k >= 0) return k; if (now_ms() > end) return -1; }
}

// Kolejka do wysyłania: każdy kawałek ma swój bufor, a wolne są na stosie `free`.
typedef struct { Queue q; u8 *room; u16 free[256], count; } Out;
static void make_out(Out *o) {
    o->room = give((u64)o->q.size * ROOM);
    for (o->count = 0; o->count < o->q.size; o->count++) o->free[o->count] = o->count;
}
static void take_back(Out *o) { u32 n; for (int k; (k = done(&o->q, &n)) >= 0;) if (o->count < o->q.size) o->free[o->count++] = (u16)k; }
static int put(Out *o, u32 header, const u8 *data, u32 n) {
    take_back(o);
    if (!o->count || header + n > ROOM) return 0;
    u16 k = o->free[--o->count];
    u8 *to = o->room + (u64)k * ROOM;
    memset(to, 0, header);
    memcpy(to + header, data, n);
    o->q.pieces[k] = (Piece){ (u64)to + offset, header + n, 0, 0 };
    offer(&o->q, k);
    return 1;
}

// ---------- konsola ----------
static Out console;
static int has_console;
static u8 text[512];
static u32 text_len;
static void start_console(Device *d) {
    u32 got;
    if (!wake(d, 0, &got) || !make_queue(d, 1, 64, &console.q)) return;
    make_out(&console);
    out8(d->common + 20, 15);
    has_console = 1;
}
void virtio_flush(void) {
    if (!has_console || !text_len) return;
    // Gdy nikt nie czyta konsoli, tekst przepada. Serwer nie może na nią czekać.
    for (u64 end = now_ms() + 20; !put(&console, 0, text, text_len) && now_ms() < end;) {}
    ring(&console.q);
    text_len = 0;
}
int virtio_put(u8 c) {
    if (!has_console) return 0;
    text[text_len++] = c;
    if (c == '\n' || text_len == sizeof text) virtio_flush();
    return 1;
}

// ---------- losowość ----------
static Queue random_queue;
static u32 *random_room;
static u32 random_left;
static int has_instruction;
static void start_random(Device *d) {
    u32 got;
    if (!wake(d, 0, &got) || !make_queue(d, 0, 8, &random_queue)) return;
    random_room = give(4096);
    out8(d->common + 20, 15);
}
u32 hw_random(void) {
    if (!random_room && has_instruction) {
        u64 v, ok = 0;
        for (int i = 0; i < 1000000 && !ok; i++) __asm__ volatile("mrs %0, s3_3_c2_c4_0\ncset %1, ne" : "=r"(v), "=r"(ok) : : "cc");
        if (ok) return (u32)v;
    }
    while (random_room && !random_left) {
        u32 n;
        random_queue.pieces[0] = (Piece){ (u64)random_room + offset, 4096, 2, 0 };
        offer(&random_queue, 0);
        if (wait_for(&random_queue, 5000, &n) < 0) break;
        random_left = n > 4096 ? 0 : n / 4;
    }
    // Udawana losowość byłaby dziurą, więc bez prawdziwej system staje.
    if (!random_left) { put_text("soos: ta maszyna nie daje losowych liczb (potrzebne virtio-rng)\n"); hw_off(73); }
    u32 v = random_room[--random_left];
    random_room[random_left] = 0;
    return v;
}

// ---------- dysk ----------
static Queue disk_queue;
static int has_disk, can_flush, read_only;
static u64 sectors, journal, data, files;
static u8 *request, *sector;
static int disk(u32 what, u64 at, u8 *data, u32 n) {
    u32 size;
    *(u32 *)request = what; *(u32 *)(request + 4) = 0; *(u64 *)(request + 8) = at;
    request[16] = 255;
    u16 last = n ? 2 : 1;
    disk_queue.pieces[0] = (Piece){ (u64)request + offset, 16, 1, 1 };
    if (n) disk_queue.pieces[1] = (Piece){ (u64)data + offset, n, (u16)(1 | (what ? 0 : 2)), 2 };
    disk_queue.pieces[last] = (Piece){ (u64)request + 16 + offset, 1, 2, 0 };
    offer(&disk_queue, 0);
    if (wait_for(&disk_queue, 30000, &size) < 0) { has_disk = 0; return 0; }
    return request[16] == 0;
}
static int transfer(u32 what, u64 at, u8 *data, u32 n) {
    for (u32 i = 0; i < n; i += 65536) if (!disk(what, at + i / 512, data + i, n - i < 65536 ? n - i : 65536)) return 0;
    return 1;
}
static const Payload *payload(void) { return (const Payload *)PAYLOAD; }
static int same_image(const char *magic) { return !memcmp(sector, magic, 8) && !memcmp(sector + 8, payload()->id, 32); }
static void start_disk(Device *d) {
    u32 got;
    if (has_disk || !d->config || !wake(d, 1 << 5 | 1 << 9, &got) || !make_queue(d, 0, 8, &disk_queue) || disk_queue.size < 4) return;
    out8(d->common + 20, 15);
    read_only = got >> 5 & 1; can_flush = got >> 9 & 1;
    sectors = (u64)in(d->config + 4) << 32 | in(d->config);
    if (!request) { request = give(4096); sector = request + 512; }
    // Maszyna może mieć też inne dyski. Soos pisze tylko po tym, z którego wystartowała.
    has_disk = disk(0, MARK, sector, 512) && same_image("SOOSDISK");
    memcpy(&data, sector + 40, 8);
    memcpy(&files, sector + 48, 8);
    // Dane leżą między obrazem a dziennikiem.
    if (!has_disk || data >= payload()->journal || payload()->journal > sectors) data = files = 0;
}
u32 hw_data_files(u64 *size) { *size = files ? payload()->journal - data : 0; return files < ~0u ? (u32)files : 0; }
int hw_data(u64 at, u8 *to, u32 n) {
    u64 size;
    return hw_data_files(&size) && has_disk && at <= size && n / 512 <= size - at && transfer(0, data + at, to, n);
}

// Paczki, które już kiedyś przyszły: najpierw te z obrazu, potem dziennik na dysku za obrazem.
static u64 in_image;
static u32 image_left;
static int journal_read;
static u32 room_for(u32 n) { return 1 + (n + 511) / 512; }
u32 hw_mail(void) {
    if (!in_image) {
        in_image = PAYLOAD + sizeof(Payload) + payload()->soos + payload()->key;
        image_left = (u32)payload()->packages;
        journal = payload()->journal;
    }
    if (image_left) { u64 n; memcpy(&n, (void *)in_image, 8); return (u32)n; }
    if (journal_read || !has_disk) return 0;
    u32 n;
    if (journal + 1 < sectors && disk(0, journal, sector, 512) && same_image("SOOSPACK")) {
        memcpy(&n, sector + 40, 4);
        if (n && n <= MAIL_SIZE && journal + room_for(n) <= sectors) return n;
    }
    journal_read = 1;
    return 0;
}
int hw_take_mail(u8 *to) {
    u32 n = hw_mail();
    if (image_left) { memcpy(to, (void *)(in_image + 8), n); in_image += 8 + n; image_left--; return 1; }
    if (!transfer(0, journal + 1, to, (n + 511) & ~511u)) { journal_read = 1; return 0; }
    journal += room_for(n);
    return 1;
}
// Nagłówek idzie na dysk po treści, więc przerwany zapis niczego nie psuje.
int hw_save(const u8 *package, u32 n) {
    if (!has_disk) return 0;
    if (read_only || journal + room_for(n) > sectors) return -1;
    u32 whole = n & ~511u;
    if (!transfer(1, journal + 1, (u8 *)package, whole)) return -1;
    memset(sector, 0, 512);
    memcpy(sector, package + whole, n - whole);
    if (n > whole && !disk(1, journal + 1 + whole / 512, sector, 512)) return -1;
    if (can_flush && !disk(4, 0, 0, 0)) return -1;
    memset(sector, 0, 512);
    memcpy(sector, "SOOSPACK", 8);
    memcpy(sector + 8, payload()->id, 32);
    memcpy(sector + 40, &n, 4);
    if (!disk(1, journal, sector, 512) || (can_flush && !disk(4, 0, 0, 0))) return -1;
    journal += room_for(n);
    return 1;
}

// ---------- sieć ----------
static Out sending;
static Queue receiving;
static u8 *received;
static int has_net;
#define HEADER 12
static void start_net(Device *d) {
    u32 got;
    if (has_net || !d->config || !wake(d, 1 << 5 | 1 << 3, &got) || !make_queue(d, 0, 256, &receiving) || !make_queue(d, 1, 256, &sending.q)) return;
    received = give((u64)receiving.size * ROOM);
    make_out(&sending);
    for (u16 i = 0; i < receiving.size; i++) {
        receiving.pieces[i] = (Piece){ (u64)received + (u64)i * ROOM + offset, ROOM, 2, 0 };
        offer(&receiving, i);
    }
    u8 mac[6] = { 2 };
    for (u32 i = 0; i < 6; i++) if (got & 1 << 5) mac[i] = in8(d->config + i); else if (i) mac[i] = (u8)hw_random();
    out8(d->common + 20, 15);
    ring(&receiving);
    has_net = 1;
    net_start(mac, got & 1 << 3 ? in16(d->config + 10) : 1500, (void *)NET);
}
void hw_poll(void) {
    u32 n;
    // Najwyżej jedna kolejka na raz, żeby zalew pakietów nie zatrzymał programów.
    for (int i = 0, k; i < receiving.size && (k = done(&receiving, &n)) >= 0; i++) {
        if (n > HEADER && n <= ROOM) net_frame(received + (u64)k * ROOM + HEADER, n - HEADER);
        offer(&receiving, (u16)k);
    }
    if (has_net) ring(&receiving);
}
int hw_send(const u8 *frame, u32 n) { return has_net && put(&sending, HEADER, frame, n); }
void hw_push(void) { if (has_net) ring(&sending.q); }

// ---------- szyna PCI ----------
void virtio_start(void) {
    u64 found[32], isar;
    u32 count = 0, buses = machine.last_bus + 1;
    __asm__ volatile("mrs %0, id_aa64isar0_el1" : "=r"(isar));
    has_instruction = isar >> 60 != 0;
    u64 bus = see(machine.ecam, (u64)buses << 20);
    for (u32 i = machine.first_bus << 5; i < buses << 5; i++) {
        u64 device = bus + ((u64)i << 15);
        if (in16(device) == 0xffff) continue;
        for (u32 k = 0; k < (in8(device + 0x0e) & 128 ? 8 : 1); k++)
            if (in16(device + k * 4096) == 0x1af4 && count < 32) found[count++] = device + k * 4096;
    }
    // Najpierw konsola, żeby było widać, co jest nie tak. Sieć potrzebuje losowości.
    static const u8 order[4] = { 3, 4, 2, 1 };
    static const u16 old[5] = { 0, 0x1000, 0x1001, 0x1003, 0x1005 };
    for (u32 k = 0; k < 4; k++) {
        for (u32 i = 0; i < count; i++) {
            Device d;
            u16 id = in16(found[i] + 2);
            if ((id != 0x1040 + order[k] && id != old[order[k]]) || !find_parts(&d, found[i])) continue;
            if (order[k] == 3 && !has_console) start_console(&d);
            if (order[k] == 4 && !random_room) start_random(&d);
            if (order[k] == 2) start_disk(&d);
            if (order[k] == 1) start_net(&d);
        }
    }
    if (!has_net) put_text("soos: nie ma karty sieciowej virtio\n");
    if (!has_disk) put_text("soos: nie ma dysku virtio, więc nowe wersje znikną po restarcie\n");
}
