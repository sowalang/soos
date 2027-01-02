# Dane na dysku

Program na soos może czytać pliki i bazę SQLite, ale na razie nic nie zapisze. Dane trafiają na serwer tylko razem z obrazem dysku, więc `./soos deploy` ich nie zmienia.

## Które pliki

`/` na soos to katalog projektu. Bez niczego więcej program czyta to, co wynika z jego zasobów:

| `sowa.toml` | Prawo |
|---|---|
| `files = { type = "Files", dir = "data" }` | `read:/data/` |
| `db = { type = "Db", url = "sqlite:shop.db" }` | `read:/shop.db` |
| `pages = { type = "Files", static = "impl/pages" }` | żadne, bo te pliki są w środku programu |

Konkretne pliki, katalogi i maski wpisuje człowiek. Ta lista zastępuje prawa z tabeli:

```toml
[soos]
read = ["data/*.csv", "shop.db", "pages/"]
```

Przy `dir = "."` lista jest konieczna, bo inaczej program czytałby cały projekt.

Każde prawo widać przy podpisywaniu, np. `+read:/data/*.csv`. Co znaczy maska, mówią [aktualizacje](../../../docs/updates.md#które-pliki-czyta-program).

## Co trafia na dysk

Na dysk trafiają tylko pliki, które obejmuje jakieś prawo. Ukryte, np. `.env`, nie trafiają nigdy, nawet z `dir`, w którym leżą. Gdy do któregoś prawa nie pasuje żaden plik, obraz nie powstaje, bo to zwykle literówka.

Plików jest najwyżej 4096, a ścieżka ma najwyżej 239 bajtów.
