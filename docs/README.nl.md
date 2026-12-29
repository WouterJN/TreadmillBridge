# Treadmill Bridge

[English](../README.md) · **Nederlands** · [Deutsch](README.de.md) · [Español](README.es.md) · [Italiano](README.it.md) · [Polski](README.pl.md) · [Português (Portugal)](README.pt.md) · [Português (Brasil)](README.pt-br.md)

[![Nieuwste versie](https://img.shields.io/github/v/release/WouterJN/TreadmillBridge)](https://github.com/WouterJN/TreadmillBridge/releases/latest)
[![Webinstaller](https://img.shields.io/badge/install-from%20your%20browser-38bdf8)](https://wouterjn.github.io/TreadmillBridge/)

**Het Zwitserse zakmes voor loopbanden met bluetooth.**

Een ESP32 van €5 die tussen je loopband en al het andere zit en alles met alles verbindt: trainingsapps, Zwift via
wifi, sporthorloges, Home Assistant, een hartslagband, Strava en je browser, **allemaal tegelijk**.

De meeste loopbanden accepteren één bluetoothverbinding, spreken één protocol en houden hun gegevens voor zichzelf.
Treadmill Bridge neemt die ene verbinding en deelt die. Meer dan 20 loopbandprotocollen worden standaard-FTMS, zodat
ook Zwift en Kinomap werken. Geen app, geen cloud, geen account.

![Treadmill Bridge in actie: dashboard, tabletmodus, programma's, geschiedenis en instellingen](demo.gif)

> Dit is de verkorte Nederlandse versie. De [Engelse README](../README.md) is volledig, met
> [alle functies](../README.md#everything-it-does), [alle instellingen](../README.md#settings), de
> [HTTP-API](../README.md#http-api) en [zelf bouwen](../README.md#development).

## Snel beginnen

1. **Koop een ESP32-bordje** van een paar euro ([welke?](#welke-esp32)) en kijk of je
   [loopband wordt ondersteund](#ondersteunde-loopbanden).
2. **Installeer vanuit je browser:** sluit het bordje aan op je computer, open de
   **[webinstaller](https://wouterjn.github.io/TreadmillBridge/)** in Chrome of Edge, klik op *Install* en kies je wifi.
3. **Zet de loopband aan** en open `http://treadmill-bridge.local`. De bridge vindt de loopband zelf; kies in je
   trainingsapp **"&lt;loopband&gt; Bridge"**.

## Wat kun je ermee?

- **Zwift of Kinomap gebruiken op een loopband die dat niet ondersteunt**, via bluetooth of wifi. Met de
  **Zwift-heuvels** (bèta) volgt de helling van de loopband de route in Zwift.
- **Trainen met een programma, zonder telefoon.** Intervallen, heuvels, een tempoloop van 5 km of "houd mijn hartslag op
  130": de bridge stelt snelheid en helling zelf in. Je kunt Zwift-workouts en GPX-routes importeren.
- **Je app en Home Assistant tegelijk gebruiken.**
- **Je horloge de echte afstand laten meten.** De bridge werkt als footpod voor Garmin, Polar, Coros en Suunto.
- **Elke training automatisch in Strava** (of intervals.icu, Runalyze, SportTracks, Smashrun), met een bericht op je
  telefoon als je klaar bent.
- **Terugkijken.** Elke training als grafiek met snelheid, helling, hartslag en tijden per kilometer; totalen; export als
  TCX, FIT en CSV.
- **Je sportkamer automatiseren** met Home Assistant: een ventilator aan boven 8 km/u, of je jaarkilometers op een
  dashboard.
- **De band overal bedienen:** starten, stoppen, pauzeren, hervatten, snelheid en helling, met veiligheidslimieten.
- **Een oude tablet als groot scherm gebruiken**, met grote cijfers, het programma en grote knoppen.
- **Onderhoud niet vergeten:** een herinnering om de band te smeren.

De webpagina's zijn er in het Nederlands, Engels, Duits, Spaans, Italiaans, Pools en Portugees (Portugal en Brazilië).

## Ondersteunde loopbanden

- **Standaardprotocollen:** FTMS (Bluetooth Fitness Machine Service) en FitShow, ook de FitShow "SW"-modules.
- **Merkprotocollen:** onder meer WalkingPad, KingSmith, PitPat, Sperax, Merach, Domyos (Decathlon), Spirit, Sole,
  Echelon, LifeSpan, Wahoo KICKR RUN, Technogym MyRun en Bowflex.
- **Loopbanden en walking pads van de PitPat-app** (bluetoothnaam vaak `PitPat-T01`): DeerRun (Q2 Urban, Z10, Z20), Superun/SupeRun, MJWW;
  modellen BA04, BA06-B1, BA09-B, BA10-B, BA16-B (vanaf versie 0.21.4, nu als bèta).
- **Via wifi:** ProForm en NordicTrack met een oudere iFit-wificonsole.
- **Elke andere loopband** met een voetsensor, zoals Stryd, Zwift RunPod of Polar Stride: alleen meten, niet bedienen.

Niet elke loopband laat zich volledig via bluetooth bedienen. In de
**[volledige tabel (Engels)](../README.md#supported-treadmills)** zie je per model of lezen (*Read*), starten en stoppen
(*Start / stop*), snelheid (*Speed*) en helling (*Incline*) werken.

## Welke ESP32?

| Bordje | Zoek op | Goed om te weten |
|---|---|---|
| **ESP32-S3 DevKit met PSRAM** (aanbevolen) | "ESP32-S3 DevKitC-1 N16R8" of "ESP32-S3-WROOM-1 N8R2" | Het meeste geheugen. Gebruik voor een R8-bordje de installatieknop voor 8 MB PSRAM. |
| **ESP32 DevKit** (klassieke ESP32) | "ESP32 DevKitC", "ESP32-WROOM-32 development board" | Goedkoop en overal te koop. Prima voor alles wat de bridge nu doet. |
| **ESP32-C3 mini** | "ESP32-C3 SuperMini" | Heel klein en goedkoop. Kleine antenne: houd hem binnen een paar meter van de loopband. |

Niet geschikt: **ESP8266** en **ESP32-S2** (geen bluetooth), **ESP32-C6 / H2** (nog geen firmware) en bordjes met minder
dan 4 MB flash. Gebruik voor de eerste installatie een **USB-datakabel**, geen kabel die alleen oplaadt. Daarna is elke
USB-lader goed. Leg de bridge op 2 tot 5 meter van de loopband, niet in een metalen frame.

## Aan de slag

### 1. Installeren

Open de **[webinstaller](https://wouterjn.github.io/TreadmillBridge/)** in Chrome of Edge, sluit de ESP32 met een
USB-kabel aan en klik op *Install*. Daarna vraagt de installer om je wifi en opent hij de instelpagina van de bridge.
Liever met `esptool` of zelf bouwen? Zie de [Engelse uitleg](../README.md#1-flash-the-firmware).

### 2. Verbinden met wifi

Heb je de webinstaller gebruikt, dan is dit al klaar. Anders opent de bridge een open hotspot **`TreadmillBridge-XXXX`**.
Verbind je telefoon ermee; de instelpagina opent vanzelf (of ga naar `http://192.168.4.1/setup`). Kies je netwerk, vul het
wachtwoord in en kies een **beheerderswachtwoord** van 8 tot 64 tekens voor de webpagina's.

Kan de bridge later 45 seconden lang geen wifi bereiken, dan komt de hotspot terug zodat je het kunt oplossen.

### 3. Het dashboard openen

Ga naar `http://treadmill-bridge.local` of het IP-adres van de bridge en log in als **`admin`** met je wachtwoord. De
pagina's gebruiken gewoon `http://`, dus zonder versleuteling: houd de bridge op je eigen netwerk en maak hem niet
bereikbaar vanaf internet.

Zet de loopband aan; de bridge vindt hem zelf. Staan er meer loopbanden in de buurt, kies dan de jouwe onder
**Instellingen → Loopband & veiligheid → Zoeken**.

**Loopband niet gevonden?** Kijk of hij aanstaat en niet verbonden is met zijn eigen app of een andere telefoon. Verschijnt
hij nog steeds niet, open dan **Bridge → Loopbandrapport**, druk op **Rapport maken** (en op **In een apparaat kijken…**)
en verstuur het met **GitHub-issue openen**. Meer is niet nodig om je loopband te kunnen toevoegen.

### 4. Home Assistant

Vul onder **Instellingen → Home Assistant** je MQTT-broker, gebruiker en wachtwoord in, sla op en herstart. Er verschijnt
een apparaat **Treadmill Bridge** met sensoren, bediening, totalen, programma's, onderhoud en firmware-updates. YAML is niet
nodig.

### 5. Apps

Verbind je trainingsapp met **"&lt;loopband&gt; Bridge"** in plaats van met de loopband zelf. Dat werkt met FTMS-apps
zoals Zwift en Kinomap. De FitShow-app blijft werken met een loopband die FitShow spreekt. Geeft je loopband zelf maar
beperkt FTMS, kies dan **altijd vertalen** onder **Instellingen → Apps & horloges → FTMS voor apps**.

### 6. Sporthorloge (optioneel)

Zet **Instellingen → Apps & horloges → Footpod voor horloges** aan, sla op en herstart. Zet eerst de loopband aan: de bridge
is alleen zichtbaar als hij met de loopband verbonden is. Voeg daarna op je horloge een sensor van het type *footpod* toe,
kies de bridge en stel snelheid en afstand in op de footpod. Horloges die alleen ANT+-footpods ondersteunen en de Apple
Watch kunnen dit niet gebruiken.

De ESP32 kan tegelijk 3 bluetoothverbindingen aan: de loopband plus twee van app, horloge, hartslagband en voetsensor.

### 7. Programma's

Open het tabblad **Programma's**. Er staan twaalf voorbeelden klaar. Druk op **Start**, of op **Bewerken** om een programma te
bekijken en aan te passen. Je kunt ook `.zwo`-, `.gpx`-, `.xml`- en `.txt`-bestanden importeren. Een regel bestaat uit een
tijd of afstand, een snelheid en eventueel een helling:

```
name: Heuvels en intervallen
5:00 5 1            5 minuten op 5 km/u, 1 % helling
repeat 6
 1:00 9             zes keer 1 minuut op 9 km/u …
 2:00 5.5           … en 2 minuten op 5,5 km/u
end
10:00 6-8 2-6       oplopend: van 6 naar 8 km/u en van 2 naar 6 %
1km 10              een kilometer op 10 km/u
20:00 hr 135 max 8  20 minuten op hartslag 135, nooit sneller dan 8 km/u
5:00 4.5 0
```

### 8. Uploads en meldingen (optioneel)

Open onder **Instellingen → Uploaden & delen** een dienst en volg de stappen: **Strava**, **intervals.icu**, **Runalyze**,
**SportTracks**, **Smashrun**, een eigen **webhook**, of een melding via **ntfy**, **Pushover** of **Telegram**. Voor Strava
heb je een eigen API-applicatie nodig, en die kun je sinds juni 2026 alleen maken met een betaald Strava-abonnement.
intervals.icu en Runalyze werken met een gratis account.

Trainingen van 1 minuut of langer worden ongeveer 2 minuten na het stoppen van de band verstuurd, zodra er geen app meer
verbonden is. Voor sommige diensten herstart de bridge even; bluetooth is dan ongeveer 30 seconden weg.

### 9. Zwift via wifi en Zwift-heuvels (optioneel)

- **Zwift via wifi:** zet het aan onder **Instellingen → Apps & horloges → Zwift via wifi**, sla op en herstart. De bridge
  verschijnt dan in het koppelscherm van Zwift als loopband op het netwerk.
- **Zwift-heuvels** (bèta): zet **Instellingen → Apps & horloges → Zwift-heuvels** aan en kies de **heuvelsterkte** (50 %
  maakt van een klim van 10 % een helling van 5 %). Koppel de bridge in Zwift via bluetooth, ook als bestuurbaar apparaat
  als Zwift dat aanbiedt. Zwift bepaalt welke accounts dit krijgen.

### Tabletmodus

Tik in het menu op **Tablet** of open `http://treadmill-bridge.local/#tablet`. Tabletmodus vraagt je telefoon of tablet om
het scherm aan te houden. Open je hem via een bladwijzer, dan moet je soms eerst één keer op het scherm tikken. Gaat het
scherm toch uit, zet de schermtime-out van je apparaat dan op "nooit" tijdens het trainen.

### Updates

De bridge kijkt elke week of er een nieuwe versie is. Onder **Bridge → Firmware** kun je nu controleren, met één klik
installeren of het **bèta**-kanaal kiezen. Home Assistant toont dezelfde update. Wat er per versie verandert, staat in de
[changelog (Engels)](../CHANGELOG.md).

## Schermafbeeldingen

![Dashboard met een lopend programma](screenshots/workout.png)

| Programma's | Tabletmodus |
|---|---|
| ![Programma's en de editor](screenshots/programs.png) | ![Tabletmodus](screenshots/tablet.png) |

![Een eerdere training: grafiek, samenvatting en tijden per kilometer](screenshots/workout-chart.png)

## Veiligheid

Je bedient een bewegende band op afstand. Daarom:

- Houd de **veiligheidssleutel** van de loopband vast aan je kleding en binnen bereik. De stopknop op de console en de
  veiligheidssleutel werken altijd, los van de bridge.
- **STOP** werkt zonder wachtwoord op de webpagina (ook met spatie of Esc), in tabletmodus, in Home Assistant en in apps.
- **Sommige loopbanden kan de bridge niet stoppen.** Staat er in de [tabel](../README.md#supported-treadmills) een — onder
  *Start / stop*, dan hebben STOP, automatisch stoppen en de maximale looptijd geen effect op de band: gebruik de console.
  Een **Wahoo KICKR RUN** stopt pas na een duw op zijn hendel.
- **Automatisch stoppen** (**Instellingen → Loopband & veiligheid**, standaard uit): is de band via de bridge gestart, dan
  stopt hij vanzelf als de pagina of Home Assistant een ingestelde tijd niets laat horen. Zet dit aan als een telefoon of
  tablet de band bedient terwijl er misschien niemand op let.
- Start de band alleen op afstand als er iemand op of naast de loopband staat.

## Meehelpen

- **Je loopband, app, horloge of bordje:** werkt het? Laat het weten met een
  [loopbandrapport](https://github.com/WouterJN/TreadmillBridge/issues/new?template=treadmill_report.yml) of in de
  [discussies](https://github.com/WouterJN/TreadmillBridge/discussions).
- **Vertaling:** klinkt iets niet goed? Verbeteringen zijn welkom. De teksten van de webpagina's staan in
  `firmware/web/i18n/nl.json`, deze pagina is `docs/README.nl.md`.
- **Ideeën:** open een [verzoek](https://github.com/WouterJN/TreadmillBridge/issues/new?template=feature_request.yml).

## Disclaimer en licentie

Dit is een onafhankelijk hobbyproject. Het is niet verbonden aan of goedgekeurd door FitShow, Zwift, Kinomap, Strava of een
loopbandfabrikant. Alle productnamen zijn merken van hun eigenaren. Gebruik is op eigen risico. Licentie: [MIT](../LICENSE).
