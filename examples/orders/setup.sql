-- Uruchom w swojej bazie jako jej właściciel: psql -f setup.sql BAZA, a potem ustaw hasło poleceniem \password soos_reader.
create table orders (number int primary key, customer text not null, total int not null check (total >= 0));
insert into orders values (1, 'Jan', 35), (2, 'Ewa', 120), (3, 'Księgarnia Żółw', 980);

-- Program na soos może tylko czytać, bo pilnuje tego baza: ten użytkownik nie ma prawa do niczego poza select na jednej tabeli.
create role soos_reader login connection limit 10;
grant select on orders to soos_reader;
