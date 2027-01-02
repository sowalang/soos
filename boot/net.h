// Sieć: ARP, IPv4, ping, DHCP, DNS i TCP w obie strony. Nie zna sprzętu, więc boot/net_fuzz.c sprawdza ją na Macu losowymi pakietami.
#include "library.h"
#define CONNS 256
#define RX 32768u
#define TX 65536u
#define NET_MEMORY (CONNS * (u64)(RX + TX))

// To daje jądro.
int hw_send(const u8 *frame, u32 n);    // 0: karta nie ma miejsca
u32 hw_random(void);
u64 now_ms(void);
void net_event(int owner);
void net_address(u32 ip);

void net_start(const u8 *mac, u32 mtu, void *memory);
void net_frame(const u8 *f, u32 n);
void net_tick(void);                    // DHCP i ponowne wysyłanie
void net_flush(void);                   // dane i potwierdzenia, które czekają na wysłanie
int net_listen(int owner, u32 port);    // 0: port jest zajęty
int net_accept(int owner, u32 port, u32 *ip);   // -1: nikt nie czeka
// Łączy się z serwerem o tej nazwie albo adresie, np. 10.0.0.5. Wraca od razu, a o wyniku mówi net_state. -1: zła nazwa albo nie ma już miejsca.
int net_connect(int owner, const char *name, u32 port);
// Liczba bajtów, 0 po końcu danych, -1 gdy trzeba czekać, -2 gdy połączenia już nie ma.
i64 net_read(int owner, u32 c, u8 *to, u64 n, int peek);
i64 net_write(int owner, u32 c, const u8 *from, u64 n);
void net_close(int owner, u32 c, int all);      // all: 0 kończy tylko wysyłanie
u8 net_state(int owner, u32 c);         // 1 można czytać, 2 można pisać, 4 koniec danych, 8 połączenia już nie ma
// Po nieudanym łączeniu cztery górne bity mówią dlaczego: 1 serwer odmówił, 2 nikt nie odpowiada, 3 nie ma takiej nazwy.
void net_drop(int owner);               // program się skończył
