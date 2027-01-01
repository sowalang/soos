# Program z katalogu

`pack app` robi paczkę prosto z projektu w Sowie. Człowiek nie podaje nazwy, wersji ani portów drugi raz.

## Polecenie z sowa.toml

Nazwa to `name` z `[project]`, a porty to `listen` każdego zasobu `Server`. Wersja to numer następnego podpisu plus 1, więc zawsze rośnie.

Port, którego serwer jeszcze nie zna, dostaje w poleceniu znak `+`. Człowiek widzi go wtedy przy podpisywaniu jako nowe prawo.

## Co się nie nada

soos daje programowi serwer, zegar, losowość i terminal. Program z bazą, plikami albo połączeniami wychodzącymi odpada już przy pakowaniu, a nie dopiero na serwerze.

`listen` musi zaczynać się od `0.0.0.0`, bo pod `127.0.0.1` strony nie widać z sieci. Port 7070 zajmuje soos: przychodzą nim nowe wersje.
