# soos w przeglądarce

[soos.html](soos.html) to cały system na jednej stronie. Pobierz plik („Download raw file”) i otwórz go w przeglądarce. Nie trzeba niczego instalować, a strona działa bez internetu.

- **Dom:** włóż program, zobacz, jakich praw chce, i zgódź się na niego w konsoli, np. `approve site`. Strona z programu otworzy się obok.
- **Serwer:** wyślij wersję 1 i 2, a potem podróbkę. soos przyjmie tylko to, co ma dobry podpis.

Co jest prawdziwe, a co emulowane, opisuje [Strona z soos](../../tools/web/docs/page.md).

Plik robi `./soos web examples/browser/soos.html`. Po zmianie w `boot/`, `impl/`, `web/` albo w `examples/site` zrób go od nowa i sprawdź: `sh web/test.sh examples/browser/soos.html`.
