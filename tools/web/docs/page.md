# Strona z soos

`./soos web PLIK.html` robi stronę, na której soos działa w przeglądarce. Wystarczy ją otworzyć.

## Jeden plik

Wszystko jest w środku jednego pliku: procesor, jądro, soos i paczki na próbę. Strona niczego nie pobiera i niczego nie wysyła, więc działa też bez internetu i prosto z dysku.

## Co jest emulowane

Procesor ARM64, pamięć, zegar, klawiatura, skrzynka na paczki i karta sieciowa. Jądro, soos i programy są te same co na Macu i nie wiedzą, że to strona.

Po drugiej stronie karty jest mała sieć: przydziela adres 10.0.0.2 i otwiera strony z programów w ramce obok konsoli. Do prawdziwego internetu nie ma z niej wyjścia.

Procesor umie tylko instrukcje, których potrzebują programy z clanga i z kompilatora Rusta. Nieznana instrukcja zatrzymuje program, a nie daje złego wyniku.

## Klucz na próbę

Paczki dla serwera są podpisane kluczem, który powstaje przy budowaniu strony i zaraz potem znika. Prawdziwego klucza nie wolno tu użyć: ktoś mógłby wyjąć paczkę ze strony i wysłać ją na prawdziwy serwer.

Podróbka to wersja 2 z jednym zmienionym bitem. Po złej paczce soos robi przerwę, więc następna czeka około 20 sekund.

## Czego strona nie pokazuje

- Dysku. „Wyłącz i włącz” oddaje serwerowi przyjęte paczki z pamięci strony, a po jej zamknięciu wszystko znika.
- Prawdziwej prędkości. Sprawdzenie podpisu trwa tu około 2 sekund.
