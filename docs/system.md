# System

soos nie ma roota. Program dostaje tylko te prawa, które zatwierdził człowiek.

## Zgoda człowieka

W domu paczki nie mają podpisu, bo przy klawiaturze siedzi człowiek. Agent wkłada nową wersję do skrzynki, a soos pokazuje, jakich praw chce. Nic się nie zmienia, dopóki człowiek nie napisze `approve`. Poprzednia wersja zostaje, więc `undo` do niej wraca.

## Serwer

Na serwerze nie działa żadne polecenie z klawiatury. Liczy się tylko paczka z dobrym [podpisem](updates.md#podpis).

## Programy

Każdy program ma własną pamięć: swój kod, którego nie może zmienić, 32 MB na dane i 2 MB na stos. Jądra, sprzętu i innych programów nie widzi. Gdy po nie sięgnie, jądro go zatrzymuje, a reszta działa dalej.

Program może poprosić jądro tylko o pięć rzeczy: wypisz tekst, podaj czas, podaj losowe bajty, uśpij mnie i zakończ. Co 10 ms jądro oddaje procesor następnemu, więc pętla bez końca nikogo nie blokuje. Naraz działają najwyżej cztery programy.

Tekst programu ma na początku jego nazwę, np. `shop | `, a znaki sterujące terminalem zamieniają się w `?`. Program nie może więc udawać konsoli i wyłudzić zgody.

Nowa wersja zajmuje miejsce starej od razu. Gdy się zepsuje, system sam nie wraca do poprzedniej: trzeba `undo`.
