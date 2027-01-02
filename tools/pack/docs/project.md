# Program z katalogu

`pack app` robi paczkę prosto z projektu w Sowie. Człowiek nie podaje nazwy, wersji ani portów drugi raz.

## Polecenie z sowa.toml

Nazwa to `name` z `[project]`, porty to `listen` każdego zasobu `Server`, a pliki do czytania wynikają z `Files` i `Db` albo z [listy człowieka](data.md#które-pliki). Wersja to numer następnego podpisu plus 1, więc zawsze rośnie.

Prawo, którego serwer jeszcze nie zna, dostaje w poleceniu znak `+`. Człowiek widzi go wtedy przy podpisywaniu jako nowe prawo.

## Co się nie nada

soos daje programowi serwer, zegar, losowość, terminal oraz pliki i bazę SQLite [do czytania](data.md#dane-na-dysku). Program z połączeniami wychodzącymi albo z bazą PostgreSQL odpada już przy pakowaniu, a nie dopiero na serwerze. Zapis do pliku albo bazy kończy się na soos błędem.

`listen` musi zaczynać się od `0.0.0.0`, bo pod `127.0.0.1` strony nie widać z sieci. Port 7070 zajmuje soos: przychodzą nim nowe wersje.
