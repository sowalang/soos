# Podpisywanie

Klucz leży na komputerze człowieka, a nie na serwerze ani u agenta. Kto ma plik `secret`, może zmienić programy na każdym serwerze, który zna ten klucz.

## Zgoda

Przed podpisem narzędzie pokazuje linię polecenia z paczki i osobno nowe prawa. Podpis powstaje dopiero po wpisaniu `tak`.

## Numer

Każdy podpis zużywa jeden numer z pliku `next`, a klucz ma ich 1024. Dwa różne podpisy z tym samym numerem pozwalają podrobić następny, więc nowy numer jest zapisany, zanim powstanie podpis. Z tego samego powodu nie wolno odtwarzać katalogu klucza z kopii ani używać go na dwóch komputerach.
