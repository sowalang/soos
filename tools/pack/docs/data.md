# Dane na dysku

Program na soos może czytać pliki i bazę SQLite, ale na razie nic nie zapisze. Dane trafiają na serwer tylko razem z obrazem dysku, więc `./soos deploy` ich nie zmienia.

## Które pliki

`/` na soos to katalog projektu. Bez niczego więcej program czyta to, co wynika z jego zasobów:

| `sowa.toml` | Prawo |
|---|---|
| `files = { type = "Files", dir = "data" }` | `read:/data/` |
| `db = { type = "Db", url = "sqlite:shop.db" }` | `read:/shop.db` |
| `pages = { type = "Files", static = "impl/pages" }` | żadne, bo te pliki są w środku programu |
| `db = { type = "Tcp", url = "postgres://db.webid.pl:5432/sklep", ca = "certs/ca.pem" }` | `read:/certs/ca.pem` i [`host:db.webid.pl:5432`](project.md#serwer-z-którym-łączy-się-program) |

Konkretne pliki, katalogi i maski wpisuje człowiek. Ta lista zastępuje prawa do czytania z tabeli. Zostaje tylko plik `ca`, bo bez niego program nie połączy się z serwerem:

```toml
[soos]
read = ["data/*.csv", "shop.db", "pages/"]
```

Przy `dir = "."` lista jest konieczna, bo inaczej program czytałby cały projekt.

Każde prawo widać przy podpisywaniu, np. `+read:/data/*.csv`. Co znaczy maska, mówią [aktualizacje](../../../docs/updates.md#które-pliki-czyta-program).

## Co trafia na dysk

Na dysk trafiają tylko pliki, które obejmuje jakieś prawo. Ukryte, np. `.env`, nie trafiają nigdy, nawet z `dir`, w którym leżą. Gdy do któregoś prawa nie pasuje żaden plik, obraz nie powstaje, bo to zwykle literówka.

Plików jest najwyżej 4096, a ścieżka ma najwyżej 239 bajtów.

## Hasła

Login do bazy stoi w pliku `.env` obok `sowa.toml`, a w `sowa.toml` jest tylko nazwa zmiennej:

```toml
db = { type = "Tcp", url = "postgres://db.webid.pl:5432/sklep", login_env = "DB_LOGIN", ca = "certs/ca.pem" }
```

```
DB_LOGIN=czytelnik:haslo
```

`./soos image` bierze z `.env` tylko te zmienne, których ten program używa (`login_env` i `seed_env`), i zapisuje je na dysku jako `/.env/NAZWA-PROGRAMU`. Jądro daje ten plik tylko programowi o tej nazwie. Żadne prawo `read:` go nie obejmuje, a paczka z nową wersją go nie zawiera.

- **Obraz dysku zawiera hasło**, niezaszyfrowane. Dlatego plik może czytać tylko jego właściciel, a obrazu nie wysyłaj nikomu, kto nie zna tego hasła.
- **`./soos deploy` nie zmienia hasła.** Na serwerze zostaje to z obrazu, więc nowe wymaga nowego obrazu.
- Brak zmiennej w `.env` zatrzymuje budowanie obrazu.
