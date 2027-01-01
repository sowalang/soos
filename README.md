# soos

Mały system operacyjny w [Sowie](https://github.com/sowalang/sowa). W domu o wszystkim decyduje człowiek przy klawiaturze. Na serwerze nie ma logowania ani powłoki: nowa wersja programu wchodzi tylko z podpisem człowieka.

To prototyp. Nie stawiaj na nim prawdziwego serwera ([czego brakuje](#czego-brakuje)).

## Uruchomienie

Potrzebny jest Mac z Apple Silicon, narzędzia Xcode i kompilator Sowy. System startuje w małej maszynie wirtualnej (`boot/vm.c`), bez macOS pod spodem.

```sh
SOWA=~/projects/sowa/compiler/target/release/sowa
sh boot/build.sh
for p in . tools/sign tools/pack examples/shop; do (cd $p && $SOWA build); done
```

W domu:

```sh
mkdir -p inbox
.sowa/boot/vm .sowa/boot/kernel .sowa/app_rs inbox
```

Wpisz `help`. `off` wyłącza system, a Ctrl+] zamyka maszynę.

## Nowa wersja na serwerze

Raz, na swoim komputerze, zrób klucz. Plik `key/secret` nigdy nie trafia na serwer.

```sh
mkdir -m 700 key
tools/sign/.sowa/app_rs new key
```

Uruchom serwer. Dostaje tylko klucz publiczny:

```sh
mkdir -p server-inbox
.sowa/boot/vm .sowa/boot/kernel .sowa/app_rs server-inbox server $(cat key/public)
```

W drugim oknie spakuj program, podpisz go i wrzuć do skrzynki. Działa po około sekundzie:

```sh
tools/pack/.sowa/app_rs examples/shop/.sowa/app_rs .sowa/boot/app shop-1.package deploy shop 1 +port:443
tools/sign/.sowa/app_rs key shop-1.package shop-1.signed
mv shop-1.signed server-inbox/001.signed
```

Następna wersja to to samo z numerem 2 i plikiem `002.signed`. Znak `+` dajesz tylko przy prawie, którego poprzednia wersja nie miała. Powrót to podpisana paczka z jedną linią `undo shop`.

Nazwy plików muszą rosnąć tak jak podpisy, bo system czyta je po kolei.

## Co gdzie jest

- `src/` i `impl/`: zasady systemu w Sowie ([system](docs/system.md), [aktualizacje](docs/updates.md)).
- `libraries/lms`: podpisy w Sowie, według RFC 8554.
- `tools/sign` i `tools/pack`: podpisywanie i pakowanie, też w Sowie.
- `boot/`: jądro, biblioteka programów i maszyna. To C i asembler, bo Sowa nie ma dostępu do sprzętu.

## Czego brakuje

- Sieci i dysku. Prawa `port`, `folder` i `host` są sprawdzane przy instalacji, ale program nie ma jeszcze jak ich użyć.
- Pamięci po wyłączeniu. System odtwarza stan ze skrzynki, więc kto nią rządzi, może po restarcie ukryć najnowsze paczki.
- Próby nowej wersji przed podmianą i samoczynnego powrotu, gdy się zepsuje. `apps` pokazuje też programy, które jądro zatrzymało.
- Startu na prawdziwym sprzęcie i w QEMU. Sprawdzone tylko we własnej maszynie.
- Przeglądu bezpieczeństwa przez kogoś z zewnątrz.
