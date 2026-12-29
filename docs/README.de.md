# Treadmill Bridge

[English](../README.md) · [Nederlands](README.nl.md) · **Deutsch** · [Español](README.es.md) · [Italiano](README.it.md) · [Polski](README.pl.md) · [Português (Portugal)](README.pt.md) · [Português (Brasil)](README.pt-br.md)

[![Neueste Version](https://img.shields.io/github/v/release/WouterJN/TreadmillBridge)](https://github.com/WouterJN/TreadmillBridge/releases/latest)
[![Web-Installer](https://img.shields.io/badge/install-from%20your%20browser-38bdf8)](https://wouterjn.github.io/TreadmillBridge/)

**Das Schweizer Taschenmesser für Laufbänder mit Bluetooth.**

Ein ESP32 für 5 €, der zwischen deinem Laufband und allem anderen sitzt und alles mit allem verbindet: Trainings-Apps,
Zwift über WLAN, Sportuhren, Home Assistant, einen Brustgurt, Strava und deinen Browser, **alles gleichzeitig**.

Die meisten Laufbänder nehmen nur eine Bluetooth-Verbindung an, sprechen ein einziges Protokoll und behalten ihre Daten für
sich. Treadmill Bridge nimmt diese eine Verbindung und teilt sie. Aus mehr als 20 Laufband-Protokollen wird Standard-FTMS,
damit auch Zwift und Kinomap funktionieren. Keine App, keine Cloud, kein Konto.

![Treadmill Bridge in Aktion: Dashboard, Tablet-Modus, Programme, Verlauf und Einstellungen](demo.gif)

> Dies ist die gekürzte deutsche Fassung. Die [englische README](../README.md) ist vollständig, mit
> [allen Funktionen](../README.md#everything-it-does), [allen Einstellungen](../README.md#settings), der
> [HTTP-API](../README.md#http-api) und der [Anleitung für Entwickler](../README.md#development).

## Schnellstart

1. **Besorge dir ein ESP32-Board** für ein paar Euro ([welches?](#welcher-esp32)) und prüfe, ob dein
   [Laufband unterstützt wird](#unterstützte-laufbänder).
2. **Installiere im Browser:** Schließe das Board an deinen Computer an, öffne den
   **[Web-Installer](https://wouterjn.github.io/TreadmillBridge/)** in Chrome oder Edge, klicke auf *Install* und wähle dein
   WLAN.
3. **Schalte das Laufband ein** und öffne `http://treadmill-bridge.local`. Die Bridge findet das Laufband selbst; wähle in
   deiner Trainings-App **"&lt;Laufband&gt; Bridge"**.

## Was du damit machen kannst

- **Zwift oder Kinomap auf einem Laufband nutzen, das sie nicht unterstützt**, über Bluetooth oder WLAN. Mit den
  **Zwift-Anstiegen** (Beta) folgt die Steigung des Laufbands der Strecke in Zwift.
- **Nach Plan trainieren, ohne Handy.** Intervalle, Hügel, ein Tempolauf über 5 km oder "halte meine Herzfrequenz bei 130":
  Die Bridge stellt Tempo und Steigung selbst ein. Zwift-Workouts und GPX-Strecken lassen sich importieren.
- **App und Home Assistant gleichzeitig nutzen.**
- **Die Uhr die echte Distanz aufzeichnen lassen.** Die Bridge arbeitet als Footpod für Garmin, Polar, Coros und Suunto.
- **Jedes Training automatisch in Strava** (oder intervals.icu, Runalyze, SportTracks, Smashrun), mit einer Nachricht aufs
  Handy, wenn du fertig bist.
- **Zurückblicken.** Jedes Training als Diagramm mit Tempo, Steigung, Herzfrequenz und Zeiten pro Kilometer; Gesamtwerte;
  Export als TCX, FIT und CSV.
- **Den Trainingsraum automatisieren** mit Home Assistant: ein Ventilator ab 8 km/h oder deine Jahreskilometer auf einem
  Dashboard.
- **Das Band von überall steuern:** Start, Stopp, Pause, Fortsetzen, Tempo und Steigung, mit Sicherheitsgrenzen.
- **Ein altes Tablet als großes Display nutzen**, mit großen Zahlen, dem Programm und großen Tasten.
- **Die Wartung nicht vergessen:** eine Erinnerung, das Band zu schmieren.

Die Webseiten gibt es auf Deutsch, Englisch, Niederländisch, Spanisch, Italienisch, Polnisch und Portugiesisch (Portugal und
Brasilien).

## Unterstützte Laufbänder

- **Standardprotokolle:** FTMS (Bluetooth Fitness Machine Service) und FitShow, auch die FitShow-Module "SW".
- **Markenprotokolle:** unter anderem WalkingPad, KingSmith, PitPat, Sperax, Merach, Domyos (Decathlon), Spirit, Sole,
  Echelon, LifeSpan, Wahoo KICKR RUN, Technogym MyRun und Bowflex.
- **PitPat-App-Laufbänder und Walking Pads** (Bluetooth-Name oft `PitPat-T01`): DeerRun (Q2 Urban, Z10, Z20), Superun/SupeRun, MJWW;
  Modelle BA04, BA06-B1, BA09-B, BA10-B, BA16-B (ab Version 0.21.4, jetzt als Beta).
- **Über WLAN:** ProForm und NordicTrack mit einer älteren iFit-WLAN-Konsole.
- **Jedes andere Laufband** mit einem Fußsensor wie Stryd, Zwift RunPod oder Polar Stride: nur messen, nicht steuern.

Nicht jedes Laufband lässt sich vollständig über Bluetooth steuern. Die
**[vollständige Tabelle (Englisch)](../README.md#supported-treadmills)** zeigt für jedes Modell, ob Lesen (*Read*), Starten
und Stoppen (*Start / stop*), Tempo (*Speed*) und Steigung (*Incline*) funktionieren.

## Welcher ESP32?

| Board | Suchbegriff | Gut zu wissen |
|---|---|---|
| **ESP32-S3 DevKit mit PSRAM** (empfohlen) | "ESP32-S3 DevKitC-1 N16R8" oder "ESP32-S3-WROOM-1 N8R2" | Der meiste Speicher. Nimm für ein R8-Board die Installationstaste für 8 MB PSRAM. |
| **ESP32 DevKit** (klassischer ESP32) | "ESP32 DevKitC", "ESP32-WROOM-32 development board" | Günstig und überall erhältlich. Reicht für alles, was die Bridge heute macht. |
| **ESP32-C3 mini** | "ESP32-C3 SuperMini" | Winzig und sehr günstig. Kleine Antenne: höchstens ein paar Meter vom Laufband entfernt. |

Nicht geeignet: **ESP8266** und **ESP32-S2** (kein Bluetooth), **ESP32-C6 / H2** (noch keine Firmware) und Boards mit weniger
als 4 MB Flash. Nimm für die erste Installation ein **USB-Datenkabel**, kein reines Ladekabel. Danach reicht jedes
USB-Ladegerät. Platziere die Bridge 2 bis 5 Meter vom Laufband entfernt, nicht in einem Metallrahmen.

## Erste Schritte

### 1. Installieren

Öffne den **[Web-Installer](https://wouterjn.github.io/TreadmillBridge/)** in Chrome oder Edge, schließe den ESP32 mit einem
USB-Kabel an und klicke auf *Install*. Danach fragt der Installer nach deinem WLAN und öffnet die Einrichtungsseite der
Bridge. Lieber mit `esptool` oder selbst bauen? Siehe die [englische Anleitung](../README.md#1-flash-the-firmware).

### 2. Mit dem WLAN verbinden

Mit dem Web-Installer ist das schon erledigt. Sonst öffnet die Bridge einen offenen Hotspot **`TreadmillBridge-XXXX`**.
Verbinde dein Handy damit; die Einrichtungsseite öffnet sich von selbst (oder rufe `http://192.168.4.1/setup` auf). Wähle dein
Netzwerk, gib das Passwort ein und lege ein **Admin-Passwort** mit 8 bis 64 Zeichen für die Webseiten fest.

Erreicht die Bridge später 45 Sekunden lang kein WLAN, kommt der Hotspot zurück, damit du es beheben kannst.

### 3. Das Dashboard öffnen

Öffne `http://treadmill-bridge.local` oder die IP-Adresse der Bridge und melde dich als **`admin`** mit deinem Passwort an.
Die Seiten nutzen einfaches `http://`, also ohne Verschlüsselung: Lass die Bridge in deinem eigenen Netzwerk und mache sie
nicht aus dem Internet erreichbar.

Schalte das Laufband ein; die Bridge findet es selbst. Sind mehrere Laufbänder in der Nähe, wähle deines unter
**Einstellungen → Laufband & Sicherheit → Suchen**.

**Laufband nicht gefunden?** Prüfe, ob es eingeschaltet ist und nicht mit seiner eigenen App oder einem anderen Handy
verbunden ist. Erscheint es trotzdem nicht, öffne **Bridge → Laufband-Bericht**, drücke **Bericht erstellen** (und **In ein
Gerät schauen…**) und schicke ihn mit **GitHub-Issue öffnen** ab. Mehr ist nicht nötig, um dein Laufband hinzufügen zu können.

### 4. Home Assistant

Trage unter **Einstellungen → Home Assistant** deinen MQTT-Broker, Benutzer und Passwort ein, speichere und starte neu. Es
erscheint ein Gerät **Treadmill Bridge** mit Sensoren, Steuerung, Gesamtwerten, Programmen, Wartung und Firmware-Updates.
YAML ist nicht nötig.

### 5. Apps

Verbinde deine Trainings-App mit **"&lt;Laufband&gt; Bridge"** statt mit dem Laufband selbst. Das klappt mit FTMS-Apps wie
Zwift und Kinomap. Die FitShow-App funktioniert weiter mit einem Laufband, das FitShow spricht. Bietet dein Laufband selbst nur
eingeschränktes FTMS, wähle **immer übersetzen** unter **Einstellungen → Apps & Uhren → FTMS für Apps**.

### 6. Sportuhr (optional)

Schalte **Einstellungen → Apps & Uhren → Footpod für Uhren** ein, speichere und starte neu. Schalte zuerst das Laufband ein:
Die Bridge ist nur sichtbar, solange sie mit dem Laufband verbunden ist. Füge dann auf der Uhr einen Sensor vom Typ *Footpod*
(bei manchen Uhren *Laufsensor*) hinzu, wähle die Bridge und stelle Tempo und Distanz auf den Footpod. Uhren, die nur
ANT+-Footpods unterstützen, und die Apple Watch können das nicht nutzen.

Der ESP32 schafft 3 Bluetooth-Verbindungen gleichzeitig: das Laufband plus zwei von App, Uhr, Brustgurt und Fußsensor.

### 7. Programme

Öffne den Reiter **Programme**. Zwölf Beispiele sind dabei. Drücke **Start**, oder **Bearbeiten**, um ein Programm anzusehen und
zu ändern. Du kannst auch Dateien vom Typ `.zwo`, `.gpx`, `.xml` und `.txt` importieren. Eine Zeile besteht aus einer Dauer oder
Distanz, einem Tempo und bei Bedarf einer Steigung:

```
name: Hügel und Intervalle
5:00 5 1            5 Minuten mit 5 km/h, 1 % Steigung
repeat 6
 1:00 9             sechsmal 1 Minute mit 9 km/h …
 2:00 5.5           … und 2 Minuten mit 5,5 km/h
end
10:00 6-8 2-6       ansteigend: von 6 auf 8 km/h und von 2 auf 6 %
1km 10              ein Kilometer mit 10 km/h
20:00 hr 135 max 8  20 Minuten bei Herzfrequenz 135, nie schneller als 8 km/h
5:00 4.5 0
```

### 8. Uploads und Benachrichtigungen (optional)

Öffne unter **Einstellungen → Hochladen & Teilen** einen Dienst und folge den Schritten: **Strava**, **intervals.icu**,
**Runalyze**, **SportTracks**, **Smashrun**, ein eigener **Webhook** oder eine Benachrichtigung über **ntfy**, **Pushover** oder
**Telegram**. Für Strava brauchst du eine eigene API-Anwendung, und die lässt sich seit Juni 2026 nur mit einem bezahlten
Strava-Abo anlegen. intervals.icu und Runalyze funktionieren mit einem kostenlosen Konto.

Trainings ab 1 Minute werden etwa 2 Minuten nach dem Stopp des Bands gesendet, sobald keine App mehr verbunden ist. Für manche
Dienste startet die Bridge kurz neu; Bluetooth ist dann etwa 30 Sekunden weg.

### 9. Zwift über WLAN und Zwift-Anstiege (optional)

- **Zwift über WLAN:** Schalte es unter **Einstellungen → Apps & Uhren → Zwift über WLAN** ein, speichere und starte neu. Die
  Bridge erscheint dann im Kopplungsbildschirm von Zwift als Laufband im Netzwerk.
- **Zwift-Anstiege** (Beta): Schalte **Einstellungen → Apps & Uhren → Zwift-Anstiege** ein und wähle die **Anstiegsstärke** (50 %
  machen aus einem Anstieg von 10 % eine Steigung von 5 %). Kopple die Bridge in Zwift über Bluetooth, auch als steuerbares
  Gerät, falls Zwift das anbietet. Zwift entscheidet, welche Konten das bekommen.

### Tablet-Modus

Tippe im Menü auf **Tablet** oder öffne `http://treadmill-bridge.local/#tablet`. Der Tablet-Modus bittet dein Handy oder Tablet,
den Bildschirm eingeschaltet zu lassen. Öffnest du ihn über ein Lesezeichen, musst du eventuell zuerst einmal auf den Bildschirm
tippen. Geht der Bildschirm trotzdem aus, stelle die Bildschirmabschaltung deines Geräts während des Trainings auf "nie".

### Updates

Die Bridge sucht jede Woche nach einer neuen Version. Unter **Bridge → Firmware** kannst du sofort prüfen, mit einem Klick
installieren oder den **Beta**-Kanal wählen. Home Assistant zeigt dasselbe Update an. Was sich je Version ändert, steht im
[Changelog (Englisch)](../CHANGELOG.md).

## Screenshots

![Dashboard mit laufendem Programm](screenshots/workout.png)

| Programme | Tablet-Modus |
|---|---|
| ![Programme und der Editor](screenshots/programs.png) | ![Tablet-Modus](screenshots/tablet.png) |

![Ein früheres Training: Diagramm, Zusammenfassung und Zeiten pro Kilometer](screenshots/workout-chart.png)

## Sicherheit

Du steuerst ein laufendes Band aus der Ferne. Deshalb:

- Trage den **Sicherheitsschlüssel** des Laufbands an der Kleidung und halte ihn in Reichweite. Die Stopptaste an der Konsole
  und der Sicherheitsschlüssel funktionieren immer, unabhängig von der Bridge.
- **STOP** funktioniert ohne Passwort auf der Webseite (auch mit Leertaste oder Esc), im Tablet-Modus, in Home Assistant und in
  Apps.
- **Manche Laufbänder kann die Bridge nicht stoppen.** Steht in der [Tabelle](../README.md#supported-treadmills) unter
  *Start / stop* ein —, haben STOP, Auto-Stopp und die maximale Laufzeit keine Wirkung auf das Band: Nutze die Konsole. Ein
  **Wahoo KICKR RUN** stoppt erst nach einem Druck auf seinen Hebel.
- **Auto-Stopp** (**Einstellungen → Laufband & Sicherheit**, ab Werk aus): Wurde das Band über die Bridge gestartet, stoppt es
  von selbst, wenn die Seite oder Home Assistant sich eine eingestellte Zeit lang nicht meldet. Schalte das ein, wenn ein Handy
  oder Tablet das Band steuert und vielleicht niemand darauf achtet.
- Starte das Band nur aus der Ferne, wenn jemand auf oder neben dem Laufband steht.

## Mithelfen

- **Dein Laufband, deine App, Uhr oder dein Board:** Funktioniert es? Schreib es in einem
  [Laufband-Bericht](https://github.com/WouterJN/TreadmillBridge/issues/new?template=treadmill_report.yml) oder in den
  [Diskussionen](https://github.com/WouterJN/TreadmillBridge/discussions).
- **Übersetzung:** Klingt etwas falsch? Korrekturen sind willkommen. Die Texte der Webseiten stehen in
  `firmware/web/i18n/de.json`, diese Seite ist `docs/README.de.md`.
- **Ideen:** Öffne einen [Funktionswunsch](https://github.com/WouterJN/TreadmillBridge/issues/new?template=feature_request.yml).

## Haftungsausschluss und Lizenz

Dies ist ein unabhängiges Hobbyprojekt. Es steht in keiner Verbindung zu FitShow, Zwift, Kinomap, Strava oder einem
Laufbandhersteller und wird von ihnen nicht unterstützt. Alle Produktnamen sind Marken ihrer Eigentümer. Nutzung auf eigene
Gefahr. Lizenz: [MIT](../LICENSE).
