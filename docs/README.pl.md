# Treadmill Bridge

[English](../README.md) · [Nederlands](README.nl.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Italiano](README.it.md) · **Polski** · [Português (Portugal)](README.pt.md) · [Português (Brasil)](README.pt-br.md)

[![Najnowsza wersja](https://img.shields.io/github/v/release/WouterJN/TreadmillBridge)](https://github.com/WouterJN/TreadmillBridge/releases/latest)
[![Instalator WWW](https://img.shields.io/badge/install-from%20your%20browser-38bdf8)](https://wouterjn.github.io/TreadmillBridge/)

**Szwajcarski scyzoryk dla bieżni z Bluetooth.**

ESP32 za kilkanaście złotych, który działa między Twoją bieżnią a wszystkim innym i łączy wszystko ze wszystkim: aplikacje
treningowe, Zwift przez Wi-Fi, zegarki sportowe, Home Assistant, pas tętna, Stravę i Twoją przeglądarkę — **wszystko
jednocześnie**.

Większość bieżni akceptuje tylko jedno połączenie Bluetooth, obsługuje jeden protokół i zatrzymuje dane dla siebie.
Treadmill Bridge przejmuje to jedno połączenie i je udostępnia. Ponad 20 protokołów bieżni staje się standardowym FTMS,
dzięki czemu działają również Zwift i Kinomap. Bez aplikacji, bez chmury, bez konta.

![Treadmill Bridge w akcji: panel, tryb tabletu, programy, historia i ustawienia](demo.gif)

> To jest skrócona polska wersja. [Angielski README](../README.md) jest kompletny i zawiera
> [wszystkie funkcje](../README.md#everything-it-does), [wszystkie ustawienia](../README.md#settings),
> [HTTP API](../README.md#http-api) oraz [informacje dla programistów](../README.md#development).

## Szybki start

1. **Kup płytkę ESP32** za kilkanaście–kilkadziesiąt złotych ([którą wybrać?](#które-esp32-wybrać)) i sprawdź, czy Twoja
   [bieżnia jest obsługiwana](#obsługiwane-bieżnie).
2. **Zainstaluj z poziomu przeglądarki:** podłącz płytkę do komputera, otwórz
   **[instalator WWW](https://wouterjn.github.io/TreadmillBridge/)** w Chrome lub Edge, kliknij *Install* i wybierz swoją
   sieć Wi-Fi.
3. **Włącz bieżnię** i otwórz `http://treadmill-bridge.local`. Bridge sam znajdzie bieżnię; w aplikacji treningowej wybierz
   **"&lt;bieżnia&gt; Bridge"**.

## Co możesz z nim zrobić

- **Używać Zwift lub Kinomap na bieżni, która ich nie obsługuje** — przez Bluetooth lub Wi-Fi. Dzięki **podbiegom Zwift**
  (beta) nachylenie bieżni podąża za trasą w Zwift.
- **Trenować według planu, bez telefonu.** Interwały, podbiegi, bieg tempowy na 5 km albo „utrzymuj moje tętno na poziomie
  130”: bridge sam ustawia prędkość i nachylenie. Możesz importować treningi Zwift i trasy GPX.
- **Korzystać z aplikacji i Home Assistant jednocześnie.**
- **Pozwolić zegarkowi rejestrować rzeczywisty dystans.** Bridge działa jako footpod dla Garmin, Polar, Coros i Suunto.
- **Wysyłać każdy trening automatycznie do Stravy** (lub intervals.icu, Runalyze, SportTracks, Smashrun), z powiadomieniem
  na telefon po zakończeniu.
- **Przeglądać historię.** Każdy trening jako wykres z prędkością, nachyleniem, tętnem i czasami na kilometr; łączne
  statystyki; eksport do TCX, FIT i CSV.
- **Zautomatyzować miejsce do treningu** w Home Assistant: wentylator powyżej 8 km/h albo roczny przebieg na panelu.
- **Sterować pasem z dowolnego miejsca:** start, stop, pauza, wznawianie, prędkość i nachylenie — z limitami
  bezpieczeństwa.
- **Zamienić stary tablet w duży wyświetlacz**, z ogromnymi liczbami, podglądem programu i dużymi przyciskami.
- **Nie zapomnieć o konserwacji:** przypomnienie o smarowaniu pasa.

Strony WWW są dostępne po polsku, angielsku, holendersku, niemiecku, hiszpańsku, włosku i portugalsku (Portugalia i
Brazylia).

## Obsługiwane bieżnie

- **Standardowe protokoły:** FTMS (Bluetooth Fitness Machine Service) i FitShow, w tym moduły FitShow „SW”.
- **Protokoły producentów:** m.in. WalkingPad, KingSmith, PitPat, Sperax, Merach, Domyos (Decathlon), Spirit, Sole,
  Echelon, LifeSpan, Wahoo KICKR RUN, Technogym MyRun i Bowflex.
- **Bieżnie i walking pady z aplikacją PitPat** (nazwa Bluetooth często `PitPat-T01`): DeerRun (Q2 Urban, Z10, Z20), Superun/SupeRun, MJWW;
  modele BA04, BA06-B1, BA09-B, BA10-B, BA16-B (od wersji 0.21.4, teraz w becie).
- **Przez Wi-Fi:** ProForm i NordicTrack ze starszą konsolą iFit Wi-Fi.
- **Dowolna inna bieżnia** z czujnikiem biegowym takim jak Stryd, Zwift RunPod czy Polar Stride: tylko odczyt, bez
  sterowania.

Nie każdą bieżnią da się w pełni sterować przez Bluetooth. **[Pełna tabela (po angielsku)](../README.md#supported-treadmills)**
pokazuje dla każdego modelu, czy działają odczyt (*Read*), start i stop (*Start / stop*), prędkość (*Speed*) oraz nachylenie
(*Incline*).

## Które ESP32 wybrać?

| Płytka | Czego szukać | Warto wiedzieć |
|---|---|---|
| **ESP32-S3 DevKit z PSRAM** (zalecana) | „ESP32-S3 DevKitC-1 N16R8” lub „ESP32-S3-WROOM-1 N8R2” | Najwięcej pamięci. Dla płytki R8 użyj w instalatorze przycisku dla wersji z 8 MB PSRAM. |
| **ESP32 DevKit** (klasyczny ESP32) | „ESP32 DevKitC”, „ESP32-WROOM-32 development board” | Tania i łatwo dostępna. Wystarczy do wszystkiego, co bridge dziś oferuje. |
| **ESP32-C3 mini** | „ESP32-C3 SuperMini” | Malutka i bardzo tania. Mała antena: trzymaj ją w odległości najwyżej kilku metrów od bieżni. |

Nie nadają się: **ESP8266** i **ESP32-S2** (brak Bluetooth), **ESP32-C6 / H2** (brak firmware) oraz płytki mające mniej niż
4 MB flash. Do pierwszej instalacji użyj **kabla USB z transmisją danych**, a nie samego kabla do ładowania. Później
wystarczy dowolna ładowarka USB. Umieść bridge 2–5 metrów od bieżni, z dala od metalowej ramy.

## Pierwsze kroki

### 1. Instalacja

Otwórz **[instalator WWW](https://wouterjn.github.io/TreadmillBridge/)** w Chrome lub Edge, podłącz ESP32 kablem USB i kliknij
*Install*. Następnie instalator zapyta o sieć Wi-Fi i otworzy stronę konfiguracji bridge. Wolisz `esptool` lub własną
kompilację? Zobacz [instrukcję po angielsku](../README.md#1-flash-the-firmware).

### 2. Połączenie z Wi-Fi

Jeśli użyłeś instalatora WWW, ten krok jest już gotowy. W przeciwnym razie bridge uruchomi otwarty hotspot
**`TreadmillBridge-XXXX`**. Połącz się z nim telefonem; strona konfiguracji otworzy się sama (lub wejdź na
`http://192.168.4.1/setup`). Wybierz swoją sieć, wpisz hasło i ustaw **hasło administratora** (8–64 znaki) do stron WWW.

Jeśli później bridge przez 45 sekund nie będzie mógł połączyć się z Wi-Fi, hotspot wróci, aby umożliwić poprawienie
ustawień.

### 3. Otwarcie panelu

Wejdź na `http://treadmill-bridge.local` lub na adres IP bridge i zaloguj się jako **`admin`** z ustawionym hasłem. Strony
korzystają ze zwykłego `http://`, bez szyfrowania: trzymaj bridge w swojej sieci lokalnej i nie udostępniaj go w internecie.

Włącz bieżnię; bridge znajdzie ją sam. Jeśli w pobliżu jest więcej bieżni, wybierz swoją w
**Ustawienia → Bieżnia i bezpieczeństwo → Szukaj**.

**Nie znaleziono bieżni?** Sprawdź, czy jest włączona i niepołączona ze swoją aplikacją ani innym telefonem. Jeśli nadal się
nie pojawia, otwórz **Bridge → Raport bieżni**, kliknij **Utwórz raport** (oraz **Zajrzyj do urządzenia…**) i wyślij go
przyciskiem **Otwórz zgłoszenie na GitHubie**. To wszystko, co potrzebne, by dodać obsługę Twojej bieżni.

### 4. Home Assistant

W **Ustawienia → Home Assistant** wpisz adres brokera MQTT, użytkownika i hasło, zapisz i uruchom ponownie. Pojawi się
urządzenie **Treadmill Bridge** z sensorami, sterowaniem, sumami, programami, konserwacją i aktualizacjami firmware. YAML
nie jest potrzebny.

### 5. Aplikacje

Połącz aplikację treningową z **"&lt;bieżnia&gt; Bridge"** zamiast bezpośrednio z bieżnią. Działa to z aplikacjami FTMS,
takimi jak Zwift i Kinomap. Aplikacja FitShow nadal działa z bieżnią obsługującą FitShow. Jeśli własny FTMS bieżni jest
ograniczony, wybierz **zawsze tłumacz** w **Ustawienia → Aplikacje i zegarki → FTMS dla aplikacji**.

### 6. Zegarek sportowy (opcjonalnie)

Włącz **Ustawienia → Aplikacje i zegarki → Footpod dla zegarków**, zapisz i uruchom ponownie. Najpierw włącz bieżnię:
bridge jest widoczny tylko wtedy, gdy jest z nią połączony. Następnie dodaj w zegarku czujnik typu *footpod*, wybierz bridge
i ustaw footpod jako źródło prędkości i dystansu. Zegarki obsługujące wyłącznie footpody ANT+ oraz Apple Watch nie mogą z
tego korzystać.

ESP32 obsługuje jednocześnie 3 połączenia Bluetooth: bieżnia oraz dwa spośród: aplikacja, zegarek, pas tętna i czujnik
biegowy.

### 7. Programy

Otwórz zakładkę **Programy**. Dołączonych jest dwanaście przykładów. Kliknij **Start** albo **Edytuj**, aby podejrzeć lub
zmienić program. Możesz też importować pliki `.zwo`, `.gpx`, `.xml` i `.txt`. Każda linia zawiera czas lub dystans, prędkość
i opcjonalnie nachylenie:

```
name: Podbiegi i interwały
5:00 5 1            5 minut z prędkością 5 km/h, nachylenie 1 %
repeat 6
 1:00 9             sześć razy 1 minuta z prędkością 9 km/h …
 2:00 5.5           … i 2 minuty z prędkością 5,5 km/h
end
10:00 6-8 2-6       rampa: od 6 do 8 km/h i od 2 do 6 %
1km 10              jeden kilometr z prędkością 10 km/h
20:00 hr 135 max 8  20 minut z tętnem 135, nie szybciej niż 8 km/h
5:00 4.5 0
```

### 8. Wysyłanie i powiadomienia (opcjonalnie)

W **Ustawienia → Wysyłanie i udostępnianie** otwórz usługę i wykonaj kroki konfiguracji: **Strava**, **intervals.icu**,
**Runalyze**, **SportTracks**, **Smashrun**, własny **webhook** lub powiadomienie przez **ntfy**, **Pushover** lub
**Telegram**. Dla Stravy potrzebujesz własnej aplikacji API, a od czerwca 2026 można ją utworzyć wyłącznie z płatną
subskrypcją Strava. intervals.icu i Runalyze działają na darmowym koncie.

Treningi trwające co najmniej 1 minutę są wysyłane ok. 2 minuty po zatrzymaniu pasa, gdy żadna aplikacja nie jest połączona.
Dla niektórych usług bridge uruchamia się na chwilę ponownie i przez ok. 30 sekund Bluetooth jest niedostępny.

### 9. Zwift przez Wi-Fi i podbiegi Zwift (opcjonalnie)

- **Zwift przez Wi-Fi:** włącz w **Ustawienia → Aplikacje i zegarki → Zwift przez Wi-Fi**, zapisz i uruchom ponownie.
  Bridge pojawi się na ekranie parowania Zwift jako bieżnia w sieci lokalnej.
- **Podbiegi Zwift** (beta): włącz **Ustawienia → Aplikacje i zegarki → Podbiegi Zwift** i ustaw **Siła podbiegów** (50 %
  zamienia podbieg 10 % w nachylenie 5 %). Sparuj bridge w Zwift przez Bluetooth, również jako urządzenie sterowane, jeśli
  Zwift udostępnia taką opcję. To Zwift decyduje, które konta otrzymują tę funkcję.

### Tryb tabletu

Dotknij **Tablet** w menu lub otwórz `http://treadmill-bridge.local/#tablet`. Tryb tabletu prosi telefon lub tablet o
utrzymywanie włączonego ekranu. Jeśli otwierasz go ze skrótu na ekranie głównym, może być potrzebne jedno dotknięcie ekranu.
Jeśli ekran mimo to się wyłącza, ustaw na czas treningu czas wygaszania ekranu w urządzeniu na „nigdy”.

### Aktualizacje

Bridge co tydzień sprawdza, czy dostępna jest nowa wersja. W **Bridge → Firmware** możesz sprawdzić od razu, zainstalować
jednym kliknięciem lub wybrać kanał **beta**. Home Assistant pokazuje tę samą aktualizację. Lista zmian w każdej wersji
znajduje się w [CHANGELOG (po angielsku)](../CHANGELOG.md).

## Zrzuty ekranu

![Panel z działającym programem](screenshots/workout.png)

| Programy | Tryb tabletu |
|---|---|
| ![Programy i edytor](screenshots/programs.png) | ![Tryb tabletu](screenshots/tablet.png) |

![Wcześniejszy trening: wykres, podsumowanie i czasy na kilometr](screenshots/workout-chart.png)

## Bezpieczeństwo

Sterujesz zdalnie ruchomym pasem bieżni. Dlatego:

- Zawsze miej **klucz bezpieczeństwa** bieżni przypięty do ubrania i w zasięgu ręki. Przycisk stopu na konsoli i klucz
  bezpieczeństwa działają zawsze, niezależnie od bridge.
- **STOP** działa bez hasła na stronie WWW (również spacją lub Esc), w trybie tabletu, w Home Assistant i w aplikacjach.
- **Niektórych bieżni bridge nie może zatrzymać.** Jeśli w [tabeli](../README.md#supported-treadmills) przy *Start / stop*
  widnieje —, STOP, automatyczne zatrzymanie i limit czasu nie działają na pas: użyj konsoli. **Wahoo KICKR RUN**
  zatrzymuje się dopiero po naciśnięciu swojej dźwigni.
- **Automatyczne zatrzymanie** (**Ustawienia → Bieżnia i bezpieczeństwo**, domyślnie wyłączone): jeśli pas został uruchomiony
  przez bridge, zatrzyma się sam, gdy strona lub Home Assistant przestaną odpowiadać przez ustawiony czas. Włącz tę opcję,
  jeśli telefon lub tablet steruje pasem i nikt może nie pilnować bieżni.
- Uruchamiaj pas zdalnie wyłącznie wtedy, gdy ktoś stoi na bieżni lub tuż obok niej.

## Jak pomóc

- **Twoja bieżnia, aplikacja, zegarek lub płytka:** czy wszystko działa? Opisz to w
  [raporcie bieżni](https://github.com/WouterJN/TreadmillBridge/issues/new?template=treadmill_report.yml) albo w
  [dyskusjach](https://github.com/WouterJN/TreadmillBridge/discussions).
- **Tłumaczenie:** coś brzmi nienaturalnie? Poprawki są mile widziane. Teksty stron WWW znajdują się w
  `firmware/web/i18n/pl.json`, a ta strona to `docs/README.pl.md`.
- **Pomysły:** zgłoś [propozycję funkcji](https://github.com/WouterJN/TreadmillBridge/issues/new?template=feature_request.yml).

## Zastrzeżenie prawne i licencja

To niezależny projekt hobbystyczny. Nie jest powiązany z FitShow, Zwift, Kinomap, Strava ani żadnym producentem bieżni i nie
jest przez nich wspierany. Wszystkie nazwy produktów są znakami towarowymi ich właścicieli. Korzystasz na własne ryzyko.
Licencja: [MIT](../LICENSE).
