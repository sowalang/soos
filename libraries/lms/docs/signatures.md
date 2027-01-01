# Podpisy LMS

Podpis z normy RFC 8554 (LMS_SHA256_M32 z LMOTS_SHA256_N32_W8). Opiera się tylko na skrócie SHA-256, więc jest prosty do sprawdzenia i nie złamie go komputer kwantowy.

## Numer podpisu

Jeden klucz ma skończoną liczbę podpisów: 32 albo 1024. Każdy ma numer, a dwa różne teksty podpisane tym samym numerem pozwalają podrobić następny podpis. Program, który podpisuje, musi więc zapisać zużyty numer, zanim pokaże podpis.
