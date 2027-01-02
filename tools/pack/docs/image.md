# Obraz programu

`sowa build` daje plik Mach-O, czyli program dla macOS. soos uruchamia prostszy obraz. Format Mach-O rozbiera to narzędzie na komputerze, a nie jądro, więc podłożony plik nie ma w jądrze czego zepsuć.

## Układ

Liczby mają najmłodszy bajt na początku.

| Bajty | Co |
|---|---|
| 4 | `SOOS` |
| 4 | liczba kawałków, od 1 do 8 |
| 8 i 8 | adres startu biblioteki i adres `main` programu |
| 8 razy po 24 | kawałek: adres (8), rozmiar w pliku, rozmiar w pamięci, 1 dla kodu albo 0 dla danych, 0 (po 4); niewykorzystane to zera |
| reszta | treść kawałków po kolei |

Biblioteka to funkcje, których program w Sowie oczekuje od systemu (`boot/library.c` i `boot/app.c`). Jest w każdym obrazie, więc działa z prawami programu, a nie jądra.

## Dwa programy w paczce

Program z prawem `host:` ma w paczce zaraz za swoim obrazem drugi, w tym samym układzie. To [program od TLS](../../../tls/docs/tls.md#dwa-programy). Obu dotyczy jeden podpis.

## Starsze procesory

Kompilator dla Apple Silicon używa instrukcji `ldapur` i `stlur`, których nie mają serwery z Neoverse N1. Narzędzie zamienia je na zwykłe `ldur` i `stur`. Różnią się tylko porządkiem pamięci między procesorami, a soos używa jednego.
