# Program z katalogu

`pack app` robi paczkę prosto z projektu w Sowie. Człowiek nie podaje nazwy, wersji ani portów drugi raz.

## Polecenie z sowa.toml

Nazwa to `name` z `[project]`, porty to `listen` każdego zasobu `Server`, a pliki do czytania wynikają z `Files` i `Db` albo z [listy człowieka](data.md#które-pliki). Wersja to numer następnego podpisu plus 1, więc zawsze rośnie.

Prawo, którego serwer jeszcze nie zna, dostaje w poleceniu znak `+`. Człowiek widzi go wtedy przy podpisywaniu jako nowe prawo.

## Serwer, z którym łączy się program

Z adresu zasobu `Tcp` powstaje prawo do jednego serwera i jednego portu, np. `host:db.firma.pl:5432`. Z żadnym innym jądro programu nie połączy.

- **`ca` jest konieczne.** soos nie ma listy urzędów certyfikacji, więc plik z certyfikatem daje projekt, np. `ca = "certs/ca.pem"`. Program dostaje prawo do jego czytania.
- **Nazwa ma być małymi literami, bez podkreślnika, albo być adresem IPv4.** `localhost` odpada, bo na soos nie ma innych serwerów.
- **Serwerów może być najwyżej osiem.**

Szyfruje [drugi program](../../../tls/docs/tls.md#dwa-programy), który `./soos` dołącza do paczki. Ma ten sam podpis, a działa w osobnej pamięci.

## Co się nie nada

soos daje programowi serwer, zegar, losowość, terminal, połączenie z [wybranym serwerem](#serwer-z-którym-łączy-się-program) (`Tcp`) oraz pliki i bazę SQLite [do czytania](data.md#dane-na-dysku). Program z `Http` odpada już przy pakowaniu, a nie dopiero na serwerze. Zapis do pliku albo bazy SQLite kończy się na soos błędem.

`listen` musi zaczynać się od `0.0.0.0`, bo pod `127.0.0.1` strony nie widać z sieci. Port 7070 zajmuje soos: przychodzą nim nowe wersje.
