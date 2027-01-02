# Aktualizacje

Na serwerze nie ma powłoki ani logowania, a klawiatura nie działa. Jedyna droga do zmiany to paczka podpisana kluczem człowieka.

## Kto decyduje

- Nowa wersja musi mieć wyższy numer niż ta, która działa. Inaczej ktoś mógłby podłożyć dawną wersję ze znanym błędem.
- Prawo, którego poprzednia wersja nie miała, musi być w paczce oznaczone znakiem `+`. Człowiek widzi je wtedy przy podpisywaniu. Bez `+` paczka jest odrzucana.

## Paczka

Paczka to jedna linia polecenia, a pod nią program:

```text
deploy shop 2 port:443 +folder:/data
undo shop
```

`deploy` instaluje wersję z podanymi prawami, a `undo` wraca do poprzedniej i nie ma programu. Prawa są cztery: `port:443` (program słucha na porcie), `read:/data/*.csv` (czyta pliki), `folder:/data` (czyta i zapisuje w katalogu) i `host:db.firma.pl:5432` (łączy się z serwerem).

## Które pliki czyta program

Prawo `read:` wskazuje pliki na dysku z danymi, także bazę SQLite, bo to jeden plik:

| Prawo | Co program czyta |
|---|---|
| `read:/shop.db` | jeden plik |
| `read:/data/` | wszystko w katalogu, także w podkatalogach |
| `read:/data/*.csv` | pliki pasujące do maski |
| `read:/` | cały dysk z danymi |

Gwiazdka to dowolne znaki poza `/`, więc `/data/*.csv` nie sięga do podkatalogów. Ścieżka zaczyna się od `/`, a nazwa w niej nie może zaczynać się od kropki, więc nie da się wyjść w górę przez `..`. Program może mieć najwyżej osiem praw `read:`.

Inne pliki są dla programu tak samo zamknięte jak cudza pamięć: jądro sprawdza prawo przy każdym odczycie.

## Z jakim serwerem program się łączy

Prawo `host:db.firma.pl:5432` pozwala łączyć się z tym jednym serwerem i z tym jednym portem. Bez portu, czyli `host:bank.pl`, chodzi o 443. Zamiast nazwy może być adres, np. `host:10.0.0.5:5432`. Nie ma prawa do wszystkich serwerów ani gwiazdki w nazwie, a program może mieć najwyżej osiem praw `host:`.

Program mówi jądru tylko, z którym serwerem z listy chce się połączyć. O adres z DNS pyta samo jądro, więc program nie połączy się nigdzie indziej, nawet gdy ktoś go przejmie. Czy po drugiej stronie jest prawdziwy serwer, sprawdza dopiero certyfikat TLS, bo odpowiedź DNS da się podrobić.

## Podpis

Na serwerze paczka zaczyna się od podpisu. Serwer zna tylko klucz publiczny, więc włamanie na serwer nie pozwala niczego podpisać.

Każdy podpis ma kolejny numer. Serwer przyjmuje tylko numer wyższy od ostatniego, więc nikt nie wyśle drugi raz starej, prawdziwej paczki, np. dawnego `undo`. Podrobiona paczka nie trafia nawet do dziennika, bo inaczej dałoby się go zapchać.

## Przez sieć

Paczkę wysyła się na port 7070 (`./soos deploy`). Nie trzeba do tego hasła, bo bez dobrego podpisu i tak nic się nie zmieni. Przyjęta paczka trafia na dysk, więc po restarcie serwer wraca do tej samej wersji.

Paczki sprawdza się po jednej, każda ma najwyżej 8 MB i dwie minuty na dojście. Po złej następna czeka dziewięć razy dłużej, niż trwało sprawdzanie, więc wysyłający śmieci nie zabierze więcej niż dziesiątej części procesora. Może jednak zająć port i opóźnić twoją nową wersję. Dlatego port 7070 najlepiej otworzyć w zaporze tylko dla swojego adresu.
