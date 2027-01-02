# soos

Mały system operacyjny w [Sowie](https://github.com/sowalang/sowa). W domu o wszystkim decyduje człowiek przy klawiaturze. Na serwerze nie ma logowania ani powłoki: nowa wersja programu wchodzi tylko z podpisem człowieka.

To prototyp. Nie stawiaj na nim prawdziwego serwera ([czego brakuje](#czego-brakuje)).

## Serwer WWW w trzech poleceniach

Potrzebny jest Mac z Apple Silicon, narzędzia Xcode i [kompilator Sowy](https://github.com/sowalang/sowa). Gdy `sowa` nie jest w `PATH`, podaj ją tak: `export SOWA=~/projects/sowa/compiler/target/release/sowa`.

Zrób system z programu. W pliku jest jądro, soos, twój klucz publiczny i program z `examples/site`:

```sh
./soos image examples/site site.img
```

Uruchom go w maszynie wirtualnej na Macu. Po chwili wypisze adres, który otworzysz w przeglądarce:

```sh
./soos run site.img
```

Zmień coś w programie i w drugim oknie wyślij nową wersję pod ten adres. Trwa to około sekundy, a po restarcie serwer wraca z nową wersją:

```sh
./soos deploy examples/site 192.168.64.12
```

Przed podpisem widzisz, co podpisujesz, i wpisujesz `tak`. Klucz powstaje za pierwszym razem w katalogu `key`. Zrób jego kopię i nikomu go nie dawaj: kto go ma, ten rządzi serwerem, a bez niego nie wyślesz nowej wersji.

## Własny program

Zamiast `examples/site` podaj katalog swojego projektu w Sowie. W `sowa.toml` serwer musi słuchać na `0.0.0.0`, a strony, style i obrazki z `static` trafiają do środka programu:

```toml
[resources]
web = { type = "Server", listen = "0.0.0.0:80", static = "impl/public" }
```

Program może używać serwera, zegara, losowości i terminala oraz czytać pliki, bazę SQLite i [PostgreSQL](#postgresql-do-czytania). Zapisu do plików i do SQLite [jeszcze nie ma](tools/pack/docs/project.md#co-się-nie-nada).

### Baza i pliki do czytania

Program czyta tylko to, na co się zgodzisz: konkretny plik, katalog albo maskę. Wpisujesz je w `sowa.toml`:

```toml
[resources]
db = { type = "Db", url = "sqlite:shop.db" }
files = { type = "Files", dir = "." }

[soos]
read = ["shop.db", "reports/*.csv"]
```

`./soos image` pokazuje te prawa przed podpisaniem i dokłada pliki do obrazu. Innych plików program nie przeczyta, nawet gdy ktoś się do niego włamie, bo pilnuje tego jądro. Nowe dane trafiają na serwer tylko z nowym obrazem, a `./soos deploy` zmienia sam program. Resztę opisują [dane na dysku](tools/pack/docs/data.md).

Gotowy przykład to sklep z bazą i raportami:

```sh
./soos image examples/catalog catalog.img
./soos run catalog.img
```

### PostgreSQL do czytania

Baza stoi na innym serwerze, a program pyta ją przez TLS 1.3:

```toml
[resources]
db = { type = "Tcp", url = "postgres://db.firma.pl:5432/sklep?statement_timeout=5s", login_env = "DB_LOGIN", ca = "certs/ca.pem", only = ["postgres"] }
```

Przed podpisem widzisz nowe prawo, np. `+host:db.firma.pl:5432`. Z innym serwerem ani portem program się nie połączy, bo pilnuje tego jądro. Login stoi w pliku `.env` obok `sowa.toml` i trafia [tylko do obrazu](tools/pack/docs/data.md#hasła), a nigdy do paczki.

**To, że program tylko czyta, zapewnia baza.** Daj mu użytkownika z samym `select`. Gotowy przykład z takim użytkownikiem jest w [examples/orders](examples/orders/README.md).

**Na razie tylko do dev.** Szyfruje [sotls](https://github.com/sowalang/sotls), biblioteka w Sowie, której nikt nie audytował. Do produkcji rozważamy AWS-LC. Działa w [osobnym programie bez żadnych praw](tls/docs/tls.md).

## Na prawdziwym serwerze

`site.img` to obraz całego dysku dla maszyny ARM64 z UEFI, kartą sieciową virtio i 1 GB pamięci. Wgrywa się go jak każdy obraz systemu, w miejsce wszystkiego, co jest na dysku. Sprawdzony jest tylko w maszynie wirtualnej Apple, a jeszcze w żadnej chmurze.

Nowe wersje przetrwają restart, gdy dysk jest typu virtio-blk. Przy innym soos ostrzega po `deploy`, a po restarcie działa program z obrazu.

HTTPS jeszcze nie ma, więc przed serwerem postaw coś, co go doda.

Nowe wersje przychodzą [portem 7070](docs/updates.md#przez-sieć), a soos przyjmuje tylko paczki podpisane twoim kluczem. Bez klucza nikt nic nie podmieni, ale może zająć port śmieciami i opóźnić twoją wersję. Żeby i tego uniknąć, otwórz go w zaporze tylko dla siebie.

## W przeglądarce

Gotowa strona jest w [examples/browser](examples/browser/README.md): pobierz ją i otwórz. Tak zrobisz własną:

```sh
brew install llvm
./soos web soos.html
open soos.html
```

Na stronie działa to samo jądro, ten sam soos i te same paczki, a [procesor, sieć i zegar są emulowane](tools/web/docs/page.md#co-jest-emulowane). W trybie Dom wkładasz programy i zgadzasz się na nie z klawiatury. W trybie Serwer wysyłasz nowe wersje i podróbkę, którą soos odrzuci. Strona to jeden plik, działa bez internetu i niczego nie wysyła. Po zamknięciu nic nie zostaje.

## W domu

```sh
sh boot/build.sh && $SOWA build
mkdir -p inbox
.sowa/boot/vm .sowa/boot/kernel .sowa/app_rs inbox
```

Wpisz `help`. Paczki bez podpisu (`tools/pack`) wkładasz do `inbox`, a zgodę dajesz z klawiatury. `off` wyłącza system, a Ctrl+] zamyka maszynę.

## Co gdzie jest

- `src/` i `impl/`: zasady systemu w Sowie ([system](docs/system.md), [aktualizacje](docs/updates.md)).
- `libraries/lms`: podpisy w Sowie, według RFC 8554.
- `soos`: skrypt, który uruchamia to, co niżej.
- `tools/pack`: robi z programu paczkę, a z paczki obraz dysku ([program](tools/pack/docs/project.md), [dane](tools/pack/docs/data.md), [obraz](tools/pack/docs/disk.md)).
- `tools/sign`: klucz i podpisy.
- `tls/`: [program, który szyfruje](tls/docs/tls.md) połączenia innych programów.
- `tools/web`: składa [stronę z soos](tools/web/docs/page.md) w jeden plik.
- `web/`: procesor w C, który działa w przeglądarce, oraz maszyna i strona w JavaScripcie. `sh web/test.sh soos.html` porównuje procesor z procesorem Maca i sprawdza gotową stronę w Node.
- `examples/site`: przykładowa strona.
- `examples/catalog`: sklep, który czyta bazę i pliki CSV. `examples/catalog/seed` wpisuje do bazy produkty.
- `examples/orders`: strona z zamówieniami [z PostgreSQL](examples/orders/README.md).
- `examples/browser`: soos na gotowej stronie, do otwarcia w przeglądarce.
- `boot/`: jądro, sieć, biblioteka programów i maszyny. To C i asembler, bo Sowa nie ma dostępu do sprzętu. `sh boot/test.sh` sprawdza losowymi danymi sieć, pamięć, prawa do plików, czytnik SQLite i rozmowę z programem od TLS.

## Zmiany

W każdym projekcie Sowy, który zmieniasz (`.`, `libraries/lms`, `tls`, `tools/pack`, `tools/sign`, `tools/web`, `examples/site`, `examples/catalog`, `examples/catalog/seed`, `examples/orders`), uruchom `sowa check`, `sowa test` i `sowa review --base main`. Wynik wklej do opisu PR według [zasad Sowy](https://github.com/sowalang/sowa/blob/main/docs/pull-requests.md).

## Czego brakuje

- HTTPS dla stron, IPv6 oraz zapisu do plików i SQLite. Prawo `folder` jest sprawdzane przy instalacji, ale program nie ma jeszcze jak go użyć.
- Połączeń wychodzących innych niż `Tcp`, np. `Http`.
- TLS do produkcji. Ten jest na razie tylko do dev, a rozważamy AWS-LC.
- Próby w chmurze i na prawdziwym sprzęcie. Procesory x86 nie są obsługiwane.
- Ochrony przed kimś, kto ma dostęp do dysku serwera. Może po restarcie ukryć najnowsze paczki.
- Próby nowej wersji przed podmianą i samoczynnego powrotu, gdy się zepsuje.
- Sprzątania dziennika. Po starcie soos sprawdza po kolei wszystkie paczki, więc po setkach wersji rusza dłużej. Nowy obraz zaczyna od zera.
- Przeglądu bezpieczeństwa przez kogoś z zewnątrz.
