// Maszyna wirtualna na Hypervisor.framework: pamięć, UART PL011, zegar PL031, skrzynka na paczki i PSCI.
// Skrzynka to katalog na Macu. System dostaje z niej po kolei pliki *.package i *.signed, każdy raz.
#include <Hypervisor/Hypervisor.h>
#include <dirent.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <mach-o/nlist.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define RAM 0x40000000ULL
#define RAM_SIZE 0x30000000ULL
#define APP 0x100000000ULL
#define APP_SIZE 0x04000000ULL
static uint8_t *ram, *app_mem;

typedef struct { uint8_t *data; size_t size; struct nlist_64 *syms; uint32_t nsyms; char *strs; uint32_t *indirect; uint64_t entry; } Image;

static void die(const char *m) { fprintf(stderr, "vm: %s\n", m); exit(1); }
static uint8_t *host(uint64_t a, uint64_t n) {
    if (a >= RAM && n <= RAM_SIZE && a - RAM <= RAM_SIZE - n) return ram + (a - RAM);
    if (a >= APP && n <= APP_SIZE && a - APP <= APP_SIZE - n) return app_mem + (a - APP);
    die("adres poza pamięcią maszyny"); return 0;
}

static Image load(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) die(path);
    Image m = {0};
    fseek(f, 0, SEEK_END); m.size = (size_t)ftell(f); rewind(f);
    m.data = malloc(m.size); if (fread(m.data, 1, m.size, f) != m.size) die(path); fclose(f);
    struct mach_header_64 *h = (void *)m.data;
    if (h->magic != MH_MAGIC_64) die("to nie jest plik Mach-O");
    uint8_t *p = m.data + sizeof *h;
    uint64_t text = 0;
    for (uint32_t i = 0; i < h->ncmds; i++) {
        struct load_command *c = (void *)p;
        if (c->cmd == LC_SEGMENT_64) {
            struct segment_command_64 *s = (void *)p;
            if (!strcmp(s->segname, "__TEXT")) text = s->vmaddr;
            if (s->filesize && strcmp(s->segname, "__LINKEDIT")) memcpy(host(s->vmaddr, s->vmsize), m.data + s->fileoff, s->filesize);
        } else if (c->cmd == LC_SYMTAB) {
            struct symtab_command *s = (void *)p;
            m.syms = (void *)(m.data + s->symoff); m.nsyms = s->nsyms; m.strs = (char *)m.data + s->stroff;
        } else if (c->cmd == LC_DYSYMTAB) {
            m.indirect = (void *)(m.data + ((struct dysymtab_command *)p)->indirectsymoff);
        } else if (c->cmd == LC_MAIN) {
            m.entry = text + ((struct entry_point_command *)p)->entryoff;
        }
        p += c->cmdsize;
    }
    return m;
}

static uint64_t find(Image *m, const char *name) {
    for (uint32_t i = 0; i < m->nsyms; i++)
        if ((m->syms[i].n_type & N_TYPE) == N_SECT && !strcmp(m->strs + m->syms[i].n_un.n_strx, name)) return m->syms[i].n_value;
    return 0;
}

// Podpina funkcje, które program bierze z systemu, do funkcji z kodu startowego.
static void bind(Image *app, Image *kernel) {
    struct mach_header_64 *h = (void *)app->data;
    uint8_t *p = app->data + sizeof *h;
    uint64_t missing = find(kernel, "_missing");
    for (uint32_t i = 0; i < h->ncmds; i++, p += ((struct load_command *)p)->cmdsize) {
        struct segment_command_64 *s = (void *)p;
        if (s->cmd != LC_SEGMENT_64) continue;
        struct section_64 *x = (void *)(s + 1);
        for (uint32_t k = 0; k < s->nsects; k++, x++) {
            uint32_t type = x->flags & SECTION_TYPE;
            if (type != S_LAZY_SYMBOL_POINTERS && type != S_NON_LAZY_SYMBOL_POINTERS) continue;
            for (uint64_t j = 0; j < x->size / 8; j++) {
                uint32_t n = app->indirect[x->reserved1 + j];
                if (n & (INDIRECT_SYMBOL_LOCAL | INDIRECT_SYMBOL_ABS)) continue;
                const char *name = app->strs + app->syms[n].n_un.n_strx;
                uint64_t to = find(kernel, name);
                if (!to && strcmp(name, "dyld_stub_binder")) fprintf(stderr, "vm: brak %s\n", name);
                if (!to) to = missing;
                memcpy(host(x->addr + j * 8, 8), &to, 8);
            }
        }
    }
}

static struct termios saved;
static int raw;
static void restore(void) { if (raw) tcsetattr(0, TCSANOW, &saved); }
static int next = -1;
static int ready(int ms) {
    if (next >= 0) return 1;
    struct pollfd f = { 0, POLLIN, 0 };
    if (poll(&f, 1, ms) <= 0) return 0;
    uint8_t c;
    next = read(0, &c, 1) == 1 ? c : 4;
    if (raw && next == 29) { restore(); exit(130); }   // Ctrl+] kończy maszynę
    return 1;
}

static const char *inbox;
static int is_server;
static char seen[1000][64];
static int seen_count;
static FILE *mail;
static uint32_t mail_size;
// Otwiera następny plik ze skrzynki i zwraca jego rozmiar albo 0. Zagląda do niej najwyżej 10 razy na sekundę.
static uint32_t next_mail(void) {
    static struct timespec last;
    struct timespec now;
    if (mail) return mail_size;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if ((now.tv_sec - last.tv_sec) * 1000 + (now.tv_nsec - last.tv_nsec) / 1000000 < 100) return 0;
    last = now;
    struct dirent **names;
    int n = scandir(inbox, &names, NULL, alphasort);
    for (int i = 0; i < n; i++) {
        char *f = names[i]->d_name, *dot = strrchr(f, '.');
        int known = f[0] == '.' || !dot || (strcmp(dot, ".package") && strcmp(dot, ".signed")) || strlen(f) > 63 || seen_count == 1000;
        for (int k = 0; k < seen_count; k++) known |= !strcmp(seen[k], f);
        if (!known && !mail) {
            strcpy(seen[seen_count++], f);
            char path[2000];
            snprintf(path, sizeof path, "%s/%s", inbox, f);
            mail = fopen(path, "rb");
            if (mail) { fseek(mail, 0, SEEK_END); long s = ftell(mail); rewind(mail); mail_size = s > 0 && s <= 0x800000 ? (uint32_t)s : 0; }
            if (mail && !mail_size) { fclose(mail); mail = 0; fprintf(stderr, "vm: pomijam %s: zły rozmiar\r\n", f); }
        }
        free(names[i]);
    }
    if (n >= 0) free(names);
    return mail ? mail_size : 0;
}
static void give_mail(uint64_t to) {
    if (!mail) return;
    if (fread(host(to, mail_size), 1, mail_size, mail) != mail_size) die("nie można przeczytać paczki");
    fclose(mail); mail = 0;
}

static hv_vcpu_t traced;
static uint64_t mmio_read(uint64_t a) {
    if (a == 0x090A0000) return next_mail();
    if (a == 0x09000018) return ready(0) ? 0 : 0x10;
    if (a == 0x09000000) { int c = ready(0) ? next : 0; next = -1; return (uint64_t)c; }
    if (a == 0x09010000) return (uint64_t)time(0);
    if (a == 0x09080000) return arc4random();
    if (a == 0x090C0000) return 0;      // karty sieciowej nie ma
    fprintf(stderr, "vm: odczyt spoza urządzeń %llx\n", a); exit(1);
}
static void mmio_write(uint64_t a, uint64_t v) {
    if (a == 0x090A0008) { give_mail(v); return; }
    if (a == 0x090B0000) { hv_vcpu_set_vtimer_mask(traced, false); return; }
    if (a != 0x09000000) { fprintf(stderr, "vm: zapis poza urządzenia %llx\n", a); exit(1); }
    uint8_t c = (uint8_t)v;
    if (write(1, &c, 1) != 1) exit(1);
}
#define OK(x) do { hv_return_t r_ = (x); if (r_) { fprintf(stderr, "vm: %s: %x\n", #x, r_); exit(1); } } while (0)

// SOOS_TRACE=N: po N sekundach zatrzymuje procesor i pokazuje, gdzie stoi.
static void *stop_later(void *s) { sleep((unsigned)atoi(s)); hv_vcpus_exit(&traced, 1); return 0; }
static void show(hv_vcpu_t cpu, Image *app) {
    uint64_t v, sp, esr, elr, far, fp;
    hv_vcpu_get_reg(cpu, HV_REG_PC, &v); hv_vcpu_get_reg(cpu, HV_REG_LR, &elr);
    fprintf(stderr, "\r\npc=%llx lr=%llx", v, elr);
    hv_vcpu_get_sys_reg(cpu, HV_SYS_REG_SP_EL1, &sp); hv_vcpu_get_sys_reg(cpu, HV_SYS_REG_ESR_EL1, &esr);
    hv_vcpu_get_sys_reg(cpu, HV_SYS_REG_ELR_EL1, &elr); hv_vcpu_get_sys_reg(cpu, HV_SYS_REG_FAR_EL1, &far);
    fprintf(stderr, " sp=%llx esr_el1=%llx elr_el1=%llx far_el1=%llx\r\n", sp, esr, elr, far);
    uint64_t tcr, ttbr, sctlr, mair;
    hv_vcpu_get_sys_reg(cpu, HV_SYS_REG_TCR_EL1, &tcr); hv_vcpu_get_sys_reg(cpu, HV_SYS_REG_TTBR0_EL1, &ttbr);
    hv_vcpu_get_sys_reg(cpu, HV_SYS_REG_SCTLR_EL1, &sctlr); hv_vcpu_get_sys_reg(cpu, HV_SYS_REG_MAIR_EL1, &mair);
    fprintf(stderr, "tcr=%llx ttbr0=%llx sctlr=%llx mair=%llx\r\n", tcr, ttbr, sctlr, mair);
    for (int i = 0; i < 30; i++) { hv_vcpu_get_reg(cpu, HV_REG_X0 + i, &v); fprintf(stderr, "x%d=%llx ", i, v); }
    hv_vcpu_get_reg(cpu, HV_REG_FP, &fp);
    for (int i = 0; i < 20 && fp >= RAM && fp < RAM + RAM_SIZE - 16; i++) {
        uint64_t *f = (void *)host(fp, 16); fprintf(stderr, "\r\n  z %llx", f[1]); if (f[0] <= fp) break; fp = f[0];
    }
    fprintf(stderr, "\r\n");
}

// Zapisuje pamięć tuż przed startem, dla maszyny w przeglądarce: adres jądra, adres soos, a potem niepuste strony, każda ze swoim adresem.
static void save_part(FILE *f, uint64_t at, uint64_t size) {
    static const uint8_t zeros[4096];
    for (uint64_t a = at; a < at + size; a += 4096) {
        uint8_t *p = host(a, 4096);
        if (memcmp(p, zeros, 4096) && (fwrite(&a, 8, 1, f) != 1 || fwrite(p, 4096, 1, f) != 1)) die("nie można zapisać pamięci");
    }
}
static void save_memory(const char *path, uint64_t start, uint64_t entry) {
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(&start, 8, 1, f) != 1 || fwrite(&entry, 8, 1, f) != 1) die("nie można zapisać pamięci");
    save_part(f, RAM, 0x1000000); save_part(f, APP, APP_SIZE);
    if (fclose(f)) die("nie można zapisać pamięci");
}

int main(int argc, char **argv) {
    int only_memory = argc == 5 && !strcmp(argv[3], "--memory");
    if (!only_memory && argc != 4 && (argc != 6 || strcmp(argv[4], "server"))) die("użycie: vm JĄDRO SOOS SKRZYNKA [server KLUCZ] albo vm JĄDRO SOOS --memory PLIK");
    inbox = argv[3]; is_server = argc == 6;
    ram = mmap(0, RAM_SIZE, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    app_mem = mmap(0, APP_SIZE, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (ram == MAP_FAILED || app_mem == MAP_FAILED) die("brak pamięci");
    Image kernel = load(argv[1]), app = load(argv[2]);
    bind(&app, &kernel);
    if (only_memory) { save_memory(argv[4], find(&kernel, "_start"), app.entry); return 0; }
    OK(hv_vm_create(NULL));
    OK(hv_vm_map(ram, RAM, RAM_SIZE, HV_MEMORY_READ | HV_MEMORY_WRITE | HV_MEMORY_EXEC));
    OK(hv_vm_map(app_mem, APP, APP_SIZE, HV_MEMORY_READ | HV_MEMORY_WRITE | HV_MEMORY_EXEC));
    hv_vcpu_t cpu; hv_vcpu_exit_t *e;
    OK(hv_vcpu_create(&cpu, &e, NULL));
    OK(hv_vcpu_set_reg(cpu, HV_REG_PC, find(&kernel, "_start")));
    OK(hv_vcpu_set_reg(cpu, HV_REG_CPSR, 0x3c5));
    OK(hv_vcpu_set_reg(cpu, HV_REG_X0, app.entry));
    uint64_t key = 0;
    if (is_server) { key = RAM + 0xF00000; strncpy((char *)host(key, 1024), argv[5], 1023); }
    OK(hv_vcpu_set_reg(cpu, HV_REG_X1, key));
    if (isatty(0) && !tcgetattr(0, &saved)) {
        struct termios t = saved; cfmakeraw(&t); tcsetattr(0, TCSANOW, &t); raw = 1; atexit(restore);
    }
    traced = cpu;
    pthread_t watch;
    if (getenv("SOOS_TRACE")) pthread_create(&watch, 0, stop_later, getenv("SOOS_TRACE"));
    for (;;) {
        OK(hv_vcpu_run(cpu));
        if (e->reason == HV_EXIT_REASON_CANCELED) { show(cpu, &app); exit(1); }
        uint64_t pc, esr = e->exception.syndrome, ec = esr >> 26 & 63;
        OK(hv_vcpu_get_reg(cpu, HV_REG_PC, &pc));
        if (e->reason == HV_EXIT_REASON_VTIMER_ACTIVATED) { OK(hv_vcpu_set_pending_interrupt(cpu, HV_INTERRUPT_TYPE_IRQ, true)); continue; }
        if (e->reason != HV_EXIT_REASON_EXCEPTION) die("nieoczekiwane wyjście");
        if (ec == 0x01) { if (is_server) { if (ready(0)) next = -1; usleep(100000); } else ready(100); OK(hv_vcpu_set_reg(cpu, HV_REG_PC, pc + 4)); continue; }
        if (ec == 0x16) {
            uint64_t f, code;
            OK(hv_vcpu_get_reg(cpu, HV_REG_X0, &f)); OK(hv_vcpu_get_reg(cpu, HV_REG_X1, &code));
            if (f == 0x84000008) exit((int)code);
            OK(hv_vcpu_set_reg(cpu, HV_REG_X0, (uint64_t)-1)); continue;
        }
        if (ec == 0x24 && (esr >> 24 & 1)) {
            uint64_t a = e->exception.physical_address, v = 0; uint32_t r = esr >> 16 & 31;
            if (esr >> 6 & 1) { if (r != 31) OK(hv_vcpu_get_reg(cpu, HV_REG_X0 + r, &v)); mmio_write(a, v); }
            else { v = mmio_read(a); if (r != 31) OK(hv_vcpu_set_reg(cpu, HV_REG_X0 + r, v)); }
            OK(hv_vcpu_set_reg(cpu, HV_REG_PC, pc + 4)); continue;
        }
        fprintf(stderr, "vm: esr=%llx pc=%llx adres=%llx\n", esr, pc, e->exception.physical_address); exit(1);
    }
}
