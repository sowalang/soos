# System

soos nie ma roota. Program dostaje tylko te prawa, które zatwierdził człowiek.

## Zgoda człowieka

W domu paczki nie mają podpisu, bo przy klawiaturze siedzi człowiek. Agent wkłada nową wersję do skrzynki, a soos pokazuje, jakich praw chce. Nic się nie zmienia, dopóki człowiek nie napisze `approve`. Poprzednia wersja zostaje, więc `undo` do niej wraca.

## Serwer

Na serwerze nie działa żadne polecenie z klawiatury. Liczy się tylko paczka z dobrym [podpisem](updates.md#podpis).

## Programy

Każdy program ma własną pamięć: swój kod, którego nie może zmienić (do 8 MB), 96 MB na dane i 6 MB na stos. Jądra, sprzętu i innych programów nie widzi. Gdy po nie sięgnie, jądro go zatrzymuje, a reszta działa dalej.

Program może poprosić jądro tylko o kilka rzeczy: wypisz tekst, podaj czas, podaj losowe bajty, uśpij mnie, zakończ, a do tego przyjmij połączenie, czytaj z niego, pisz i zamknij oraz czytaj plik z dysku z danymi i połącz się z serwerem. Słuchać może tylko na porcie, na który ma prawo, czytać tylko [pliki, na które ma prawo](updates.md#które-pliki-czyta-program), a łączyć się tylko z [serwerem, na który ma prawo](updates.md#z-jakim-serwerem-program-się-łączy). Co 10 ms jądro oddaje procesor następnemu, więc pętla bez końca nie blokuje innych programów. Naraz działają najwyżej cztery.

Program, który łączy się z serwerem, ma w swojej paczce drugi: [ten od TLS](../tls/docs/tls.md#dwa-programy). Liczą się wtedy jak dwa z czterech. Rozmawiają przez rurę w jądrze i razem się kończą, a drugi nie ma żadnych praw.

Hasła do bazy jądro daje tylko programowi, do którego należą. Jako pliku nie przeczyta ich nikt, także z prawem `read:/`.

Tekst programu ma na początku jego nazwę, np. `shop | `, a znaki sterujące terminalem zamieniają się w `?`. Program nie może więc udawać konsoli i wyłudzić zgody.

Plików nie da się zmienić, bo jądro umie je tylko czytać. Bazę SQLite czyta sam program (`boot/sqlite.c`), więc zepsuta baza może zaszkodzić tylko jemu.

Nowa wersja zajmuje miejsce starej od razu. Program, który padnie na serwerze, soos uruchamia po sekundzie jeszcze raz w tej samej wersji. Do poprzedniej sam nie wraca: trzeba `undo`. Wrócić można najwyżej o trzy wersje.

## Sieć

Adres daje DHCP. Jądro odpowiada na ping, słucha na portach programów i na porcie 7070, którym przychodzą [nowe wersje](updates.md#przez-sieć). Poza tym nie odpowiada na nic.

Na zewnątrz jądro łączy się tylko wtedy, gdy poprosi o to program z prawem `host:`. Adres serwera samo sprawdza w DNS z sieci. TCP/IP jest w jądrze (`boot/net.c`), a HTTP i TLS w programach, więc błąd w czytaniu zapytań albo certyfikatu nie wychodzi poza program.
