# Zamówienia z PostgreSQL

Strona, która pokazuje 20 najnowszych zamówień z bazy na innym serwerze. Może tylko czytać.

**Na razie tylko do dev**, bo [szyfrowania](../../tls/docs/tls.md) nikt jeszcze nie audytował. Nie łącz tego przykładu z prawdziwymi danymi klientów.

## Uruchomienie

1. **Baza.** Utwórz w niej tabelę i użytkownika z samym `select`, a potem ustaw mu hasło:

   ```sh
   psql -f examples/orders/setup.sql shop
   psql -c '\password soos_reader' shop
   ```

2. **Certyfikat.** PostgreSQL musi mieć `ssl = on` i wpuszczać `soos_reader` z adresu soos (`hostssl` w `pg_hba.conf`). Jeśli nie ma jeszcze certyfikatu, zrób go na nazwę, pod którą widać serwer. Gdy łączysz się po adresie, zamiast `DNS:` wpisz `IP:`.

   ```sh
   openssl req -x509 -newkey rsa:2048 -nodes -days 365 -subj "/CN=shop db" -addext "subjectAltName=DNS:db.example.com" -keyout server.key -out server.crt
   ```

   `server.key` zostaje tylko na serwerze bazy. `server.crt` albo certyfikat urzędu, który go podpisał, skopiuj do `examples/orders/certs/ca.pem`.

3. **Login.** Zapisz go w `examples/orders/.env`. Ten plik i `certs/` są w `.gitignore`.

   ```
   DB_LOGIN=soos_reader:haslo
   ```

4. **Adres.** W `sowa.toml` zamień `db.example.com:5432/shop` na swój serwer i bazę.

5. **Start.**

   ```sh
   ./soos image examples/orders orders.img
   ./soos run orders.img
   ```

## Gdy strona mówi, że zamówień teraz nie ma

Powód jest w oknie z `./soos run`, np. `certyfikat serwera jest na inną nazwę` albo `baza: 42501 …`, gdy użytkownik nie ma prawa do tabeli. Strona go nie pokazuje, bo widzi ją każdy.

## Co warto wiedzieć

- **Program odpowiada po kolei.** Gdy baza liczy długo, czekają wszyscy. Dlatego adres ma `statement_timeout=5s`, które przerywa za długie zapytanie.
- **Cały wynik zapytania jest w pamięci**, a program ma jej 96 MB. Zawsze dodawaj `limit`.
- **Obraz zawiera hasło**, niezaszyfrowane. Nie wysyłaj go nikomu, a nowe hasło wgraj [nowym obrazem](../../tools/pack/docs/data.md#hasła).
