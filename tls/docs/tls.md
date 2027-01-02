# TLS

Program, który łączy się z serwerem, rozmawia z nim przez TLS 1.3. Szyfruje [sotls](https://github.com/sowalang/sotls), biblioteka w Sowie.

**Na razie tylko do dev.** sotls nikt nie audytował, a Sowa nie gwarantuje stałego czasu działań, więc ktoś w tej samej sieci mógłby próbować odgadnąć klucz z czasu odpowiedzi. Do produkcji rozważamy AWS-LC.

## Dwa programy

Szyfrowanie działa w osobnym programie, który jądro uruchamia razem z tym właściwym:

- ma własną pamięć, więc błąd w czytaniu certyfikatu nie sięgnie danych programu,
- nie ma żadnych praw: nie łączy się z nikim, nie słucha i nie czyta plików,
- rozmawia tylko ze swoim programem, przez rurę w jądrze.

Do sieci dalej sięga sam program i tylko do serwera, na który ma prawo. Gdy jeden z tych dwóch programów się zepsuje, kończą się oba, a soos uruchamia je od nowa. Tak samo jest, gdy program od TLS odpowie czymś dziwnym albo nie odpowie przez 10 sekund. Program z TLS liczy się jak dwa z czterech, które mieszczą się naraz.

## Rozmowa

Pytanie to jeden wiersz, a bajty są w nim szesnastkowo:

| Pytanie | Znaczenie |
|---|---|
| `open 1 db.firma.pl 3082…,3082…` | zacznij połączenie 1 z tym serwerem i ufaj tym certyfikatom (DER) |
| `recv 1 1603…` | te bajty przyszły od serwera |
| `send 1 51…` | zaszyfruj te dane programu |
| `close 1` | zapomnij połączenie |

Odpowiedź to wiersz `STAN ILE_WYSŁAĆ ILE_DANYCH`, a po nim bajty do wysłania serwerowi i odszyfrowane dane. Stan 0 to uzgadnianie, 1 gotowe połączenie, 2 koniec danych od serwera, a 3 błąd. Przy błędzie na końcu wiersza jest powód, a połączenia już nie ma.

Certyfikat i nazwa serwera są sprawdzane zawsze, zanim stan zmieni się na 1. Nie da się tego wyłączyć.

Nazwa bez kropki, która kończy się cyfrą, np. `db1`, jeszcze nie działa: sotls 0.0.1 bierze ją za adres IP i zawsze odrzuca certyfikat. Podaj pełną nazwę, np. `db1.firma.pl`, albo adres IPv4.

## Zaufane certyfikaty

soos nie ma listy urzędów certyfikacji, więc program podaje własny plik: `ca = "certs/ca.pem"` w `sowa.toml`. To certyfikat urzędu, który podpisał certyfikat serwera, albo sam certyfikat serwera.

Klucz to RSA od 2048 bitów albo krzywa P-256 lub P-384, podana w certyfikacie nazwą. Wbudowany w macOS `openssl` opisuje krzywą liczbami, a taki certyfikat jest odrzucany, więc rób nim klucze RSA.
