// Wspólne dla hw_uefi.c i virtio.c.
typedef unsigned short u16;
// To, co ładowacz znalazł w tablicach UEFI, zanim oddał maszynę jądru. Adresy są fizyczne.
typedef struct { u64 ecam, gicd, gicr, uart, unix_time, ticks; u32 first_bus, last_bus, smc; } Machine;
extern Machine machine;
// Ładunek obrazu: soos, klucz publiczny i paczki. Składa go tools/pack.
typedef struct { u64 main, soos, key, packages, journal; u8 id[32]; } Payload;
#define PAYLOAD (RAM + 0x00800000UL)
#define PAYLOAD_SIZE 0x00800000UL
#define MARK 40                 // w tym sektorze dysku z obrazem jest jego identyfikator

u64 see(u64 physical, u64 size);    // adres urządzenia w jądrze
void wait_ms(u64 ms);
void virtio_start(void);
int virtio_put(u8 c);               // 0: nie ma takiej konsoli
void virtio_flush(void);
