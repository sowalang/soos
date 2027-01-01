# Obraz dysku

Serwer startuje z jednego pliku. Wgrywa się go na dysk maszyny z procesorem ARM64 i z UEFI, a takie są serwery w chmurach. W pliku jest wszystko: jądro, soos, klucz publiczny i pierwsza paczka.

Tego samego programu i klucza wychodzi zawsze ten sam obraz, bo nie ma w nim daty ani niczego losowego.

## Układ

Sektor ma 512 bajtów.

| Sektor | Co |
|---|---|
| 0–33 | tablica partycji GPT |
| 40 | `SOOSDISK` i skrót obrazu, po którym jądro poznaje swój dysk |
| od 64 | partycja FAT16 z jednym plikiem `EFI/BOOT/BOOTAA64.EFI` |
| ostatnie 33 | zapasowa tablica partycji |
| za obrazem | dziennik: paczki, które przyszły przez sieć |

`BOOTAA64.EFI` to jądro z nagłówkiem programu UEFI, a za nim ładunek: miejsce `main` w soos, rozmiar soos, rozmiar klucza, liczba paczek, pierwszy sektor dziennika (po 8 bajtów), skrót (32 bajty), soos, klucz zakończony zerem i paczki, każda po swoim rozmiarze (8 bajtów). Gdzie jest ładunek i ile ma bajtów, mówią dwie liczby po 8 bajtów od 1024 bajtu pliku.

Każda paczka w dzienniku ma sektor nagłówka (`SOOSPACK`, skrót obrazu, rozmiar), a dalej treść. Nagłówek jądro zapisuje na końcu, więc przerwany zapis niczego nie psuje. Nowy obraz ma inny skrót, więc stary dziennik przestaje się liczyć.
