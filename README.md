# Treadmill Bridge

[![Build](https://github.com/WouterJN/TreadmillBridge/actions/workflows/build.yml/badge.svg)](https://github.com/WouterJN/TreadmillBridge/actions/workflows/build.yml)
[![Latest release](https://img.shields.io/github/v/release/WouterJN/TreadmillBridge)](https://github.com/WouterJN/TreadmillBridge/releases/latest)
[![License: PolyForm Noncommercial](https://img.shields.io/badge/license-PolyForm%20Noncommercial%201.0.0-blue)](LICENSE)
[![Web installer](https://img.shields.io/badge/install-from%20your%20browser-38bdf8)](https://wouterjn.github.io/TreadmillBridge/)

**The Swiss Army knife for Bluetooth treadmills.**

A €5 ESP32 that sits between your treadmill and everything else, and connects everything with everything:
training apps, sports watches, Home Assistant, a heart-rate strap and your browser, **all at the same time**.

Most treadmills accept one Bluetooth connection, speak one protocol, and keep their data to themselves.
Treadmill Bridge takes that one connection and shares it: it is a **bridge** (one treadmill, many listeners),
a **translator** (FitShow and WalkingPad become standard FTMS, so Zwift and Kinomap work), a **remote control**
(from Home Assistant, the browser or an app), a **dashboard** (on a phone, tablet or laptop) and a **logbook**
(every workout and every kilometre, whoever started it). No app, no cloud, no account.

![Treadmill Bridge in action: dashboard, tablet mode, statistics, settings and treadmill report](docs/demo.gif)

```
 Treadmill                                          ┌──►  FTMS apps (Zwift, Kinomap, QZ, …)
 FTMS, FitShow  ◄── BLE ──►  ESP32 Treadmill  ◄─BLE─┼──►  FitShow app
 or WalkingPad                   Bridge             └──►  Sports watch as footpod (optional)
                                    │
                                    ├── MQTT  ◄──►  Home Assistant (auto-discovery)
                                    ├── Wi-Fi ◄──►  Web dashboard and tablet mode
                                    └── BLE   ◄───  Heart-rate strap (optional)
```

## What you can do with it

- **Ride Zwift or Kinomap on a treadmill that doesn't support them.** A FitShow treadmill or an older WalkingPad
  shows up in your app as a standard FTMS treadmill.
- **Use your app and Home Assistant at the same time.** No more choosing who gets the one Bluetooth connection.
- **Let your watch record the real distance.** The bridge acts as a running footpod for Garmin, Polar, Coros and
  Suunto, so an indoor run gets the treadmill's exact speed instead of a guess from your wrist.
- **Automate your workout room.** Every value is an entity in Home Assistant: switch on a fan above 8 km/h, dim the
  lights when the belt starts, send a notification after 5 km, or show your yearly kilometres on a dashboard.
- **Control the belt from anywhere.** Start, stop, pause, speed and incline from the web page, Home Assistant
  (scripts, buttons, voice assistants) or an app, with safety limits and an optional automatic stop if the controller goes silent.
- **Turn an old tablet into a big display.** Tablet mode shows huge numbers and big buttons on the treadmill.
- **Bring your own heart-rate strap.** Its heart rate goes to the dashboard, Home Assistant and, if you like, your apps.
- **Keep a logbook.** Lifetime kilometres, calories and time, the last 50 workouts, CSV export and TCX files for
  Strava or Garmin Connect.
- **Never forget maintenance.** A reminder to lubricate the belt every few hundred kilometres or months.

## Supported treadmills

| Your treadmill speaks | What the bridge does |
|---|---|
| **FTMS** (Bluetooth Fitness Machine Service, `0x1826`) | Reads and controls it over FTMS, and passes FTMS through 1:1 to your app |
| **FitShow** (service `FFF0`) | Reads and controls it over FitShow, **and translates it to FTMS**, so FTMS-only apps such as Zwift and Kinomap work with it too |
| **Both** | Uses both; you choose whether apps get the treadmill's own FTMS or the translated version |
| **WalkingPad** (KingSmith, older models such as A1, R1, P1, C1; service `FE00`) | Reads and controls the pad, and translates it to FTMS for your apps. Newer WalkingPads speak FTMS themselves |

Most treadmills that work with Zwift, Kinomap or the FitShow app speak one of these.

## Everything it does

**Connect**
- **Apps** — appears as a standard FTMS treadmill named "*&lt;name&gt; Bridge*" with speed, distance, incline,
  calories, heart rate and time, and accepts start, stop, pause, target speed and target incline from the app.
  The FitShow service is passed through 1:1 as well, so the FitShow app keeps working.
- **Sports watches** (optional) — Bluetooth running footpod (Running Speed and Cadence) with speed, distance and cadence.
- **Home Assistant** — MQTT auto-discovery: a device with sensors, controls, statistics, maintenance and a
  firmware update entity. Nothing to configure in YAML.
- **Heart-rate strap** (optional) — any strap or watch with standard Bluetooth heart rate. It can also be passed
  on to your apps and offered as a heart-rate sensor (for Zwift).

**See**
- **Web dashboard** — live workout view, controls, speed/incline/heart-rate graph, statistics, log and settings.
  Works on a phone, tablet or desktop, and installs nothing.
- **Tablet mode** — full screen with huge numbers, a big STOP button and speed and incline buttons.
- **In your language** — English, Dutch (Nederlands) and German (Deutsch); it follows the language of your device,
  or pick one under Settings → Language.
- **Extra values appear automatically** when your treadmill reports them: average speed, elevation gain, kcal/h,
  MET, remaining time, power, machine and training status.

**Remember**
- **Lifetime statistics** — total km, calories, time, steps and workouts, kept in the ESP32's flash. Every workout
  counts, whether started from the bridge, Home Assistant, an app or the console.
- **Workout history** — the last 50 workouts with date and time, as CSV; the last 30 also as **TCX** (time,
  distance, speed, heart rate) for Strava, Garmin Connect and others.
- **Maintenance reminder** — every so many km or days, on the dashboard and in Home Assistant with a
  "Maintenance done" button.

**Stay safe**
- **STOP always works**, without a password, from every screen, Home Assistant and apps.
- **Optional automatic stop** when the page or Home Assistant controlling the belt goes silent (off by default).
- **Limits** for speed, incline and run time, never above what the treadmill reports itself.
- **Optional arming**: a remote start only works shortly after "Arm".
- **Automatic return to the previous firmware** after repeated crashes.

**Easy to run**
- **Install from the browser** — the [web installer](https://wouterjn.github.io/TreadmillBridge/) flashes the
  ESP32 and sets up Wi-Fi in one go. No tools, no code.
- **Updates from GitHub** — weekly check, one-click install from the dashboard or Home Assistant, with a stable
  and a beta channel.
- **Backup and restore** — all settings and counters in one file.

## Screenshots

![Workout dashboard](docs/screenshots/workout.png)

| Graph | Stats & history |
|---|---|
| ![Graph](docs/screenshots/graph.png) | ![Stats](docs/screenshots/stats.png) |

| Tablet mode |
|---|
| ![Tablet mode](docs/screenshots/tablet.png) |

| Settings | Bridge & firmware |
|---|---|
| ![Settings](docs/screenshots/settings.png) | ![Bridge](docs/screenshots/bridge.png) |

| Log |
|---|
| ![Log](docs/screenshots/log.png) |

<p align="center"><img src="docs/screenshots/mobile.png" width="300" alt="Phone view"></p>

## What you need

- An ESP32 board with Bluetooth LE and at least 4 MB flash, powered by USB: a classic **ESP32** (DevKit,
  ESP32-PICO, …), an **ESP32-S3** or an **ESP32-C3**. These cost a few euros. See
  [Which ESP32 should I buy?](#which-esp32-should-i-buy)
- A Bluetooth treadmill that speaks **FTMS**, **FitShow** or is a **WalkingPad** (see above).
- Chrome or Edge on a computer for the web installer (or [PlatformIO](https://platformio.org/) to build it yourself).
- Optional: Home Assistant with an MQTT broker (e.g. the Mosquitto app).

### Which ESP32 should I buy?

Any of these works; search for the name in your favourite shop:

| Board | Search for | Good to know |
|---|---|---|
| **ESP32 DevKit** (classic ESP32) | "ESP32 DevKitC", "ESP32-WROOM-32 development board" | The safe choice: cheap, everywhere, dual core, good antenna. |
| **ESP32-S3 DevKit** | "ESP32-S3 DevKitC-1", "ESP32-S3-WROOM-1 N8R2" or "N16R8" | Newer and roomier, usually with USB-C. |
| **ESP32-C3 mini board** | "ESP32-C3 SuperMini" | Tiny and very cheap. Its small antenna has less range: keep it within a few metres of the treadmill. |

Not suitable: **ESP8266** and **ESP32-S2** (no Bluetooth), **ESP32-C6 / H2** (no firmware for them yet) and
boards with less than 4 MB flash.

Tips:
- Use a **USB data cable**, not a charge-only cable, for the first install. If the installer sees no port, your
  computer may need the USB driver for the board's chip (CP210x or CH340, named on the board or in the shop).
- After installing, any USB phone charger can power it. Put it near the treadmill (2–5 m is ideal), not inside
  a metal frame.
- A small case is optional; the bridge needs no buttons, screens or wiring to the treadmill.

## Getting started

### 1. Flash the firmware

**Easiest:** open the **[web installer](https://wouterjn.github.io/TreadmillBridge/)** in Chrome or Edge, connect
the ESP32 with a USB cable and click *Install*. Right after installing it asks for your Wi-Fi network and opens the
bridge's setup page, so you can skip step 2.

**Or** download the `-full.bin` for your chip from the [latest release](../../releases/latest)
(`treadmill-bridge-full.bin` for a classic ESP32, `treadmill-bridge-esp32s3-full.bin`, `treadmill-bridge-esp32c3-full.bin`)
and write it at address `0x0` with `esptool.py write_flash 0x0 <file>`.

**Or build it yourself** with PlatformIO:

```bash
git clone <this repository>
cd TreadmillBridge/firmware
pio run -e esp32dev -t upload      # first time over USB (esp32s3 / esp32c3 for those chips)
```

No configuration file is needed: everything is set in the browser.
(If you prefer, copy `include/secrets.example.h` to `include/secrets.h` to pre-fill Wi-Fi, password and MQTT.)

### 2. Connect to Wi-Fi

(Already done if you used the web installer.) On first start the bridge opens the open hotspot
**`TreadmillBridge-XXXX`**. Join it with your phone; the setup page opens by itself (otherwise browse to `http://192.168.4.1/setup`). Pick your network, enter its password and
choose an **admin password** for the web pages. The bridge then connects and shows its IP address.

If the bridge cannot reach Wi-Fi for 45 seconds later on, the hotspot comes back so you can fix it.

### 3. Open the dashboard

Browse to `http://treadmill-bridge.local` or the bridge's IP and log in as **`admin`** with your password.
Switch on the treadmill: the bridge finds it by itself. With more treadmills around, choose yours under
**Settings → Treadmill & safety → Find**.

**Treadmill not found?** Make sure it is switched on and not connected to its own app or another phone. If it still
does not show up, it may use a protocol the bridge does not know yet: open **Bridge → Treadmill report**, press
**Make report** (and **Look inside a device…** to let the bridge list your treadmill's Bluetooth services) and send it
with **Open a GitHub issue**. That is all that is needed to add support for it.

### 4. Home Assistant

Under **Settings → Network → Home Assistant (MQTT)** enter your broker, user and password, save and restart.
A **Treadmill Bridge** device appears in Home Assistant with all entities, among them:

| Type | Entities |
|---|---|
| Sensors | speed, incline, distance, workout time, calories, steps, pace, heart rate, treadmill state |
| Lifetime | total distance, total calories, total time, total steps, workouts, last workout |
| Problem | problem (fault / safety key / sleep), fault code |
| Control | start, stop, pause buttons; target speed and target incline numbers; "Arming required" switch (plus "Control armed" while arming is required) |
| Maintenance | distance and days until maintenance, maintenance due, "maintenance done" button |
| Firmware | update entity: shows a new release and installs it |
| Health | IP address, Wi-Fi signal, uptime, free memory, firmware, restart reason, restart button |

The lifetime counters are `total_increasing` sensors, so Home Assistant can show them per day, week or month in
a statistics graph, or you can add **utility meter** helpers such as "km today" and "km this week".

### 5. Apps

In your training app, connect to **"&lt;treadmill&gt; Bridge"** instead of the treadmill itself:

- **FTMS apps** (Zwift, Kinomap, QZ, and others that support Bluetooth treadmills): pick the bridge as your
  treadmill. Speed, distance and incline come in live; apps that control the treadmill can set speed and incline.
- **FitShow app**: everything works as before (not for a WalkingPad: use an FTMS app instead).

Home Assistant keeps reading along, and can adjust speed and incline during an app workout.
Under **Settings → Apps & watches → FTMS for apps** you choose whether apps get the treadmill's own FTMS ("auto")
or FTMS translated from FitShow ("always translate", useful when a treadmill's own FTMS is limited).

### 6. Sports watch (optional)

Turn on **Settings → Apps & watches → Footpod for watches**, save and restart. On the watch, add a sensor of type
*foot pod* (Garmin: *Sensors & Accessories → Add → Foot Pod*), pick the bridge and set the speed and distance
source to the foot pod. Then start an *indoor run* or *treadmill* activity. Watches that only support ANT+
footpods, and the Apple Watch, cannot use it.

The ESP32 holds at most 3 Bluetooth connections at once: the treadmill, plus two of app, watch and heart-rate strap.

### Tablet mode

Tap **Tablet** in the menu, or open `http://treadmill-bridge.local/#tablet` (handy as a home-screen bookmark).
Browsers only keep the screen on over https, so set the tablet's own screen timeout to "never" while you train.

### Updates

The bridge checks GitHub for a new release every Sunday night. Under **Bridge → Firmware** you can check now,
install with one click, turn the weekly check off, or choose the **beta** channel to get pre-releases before
everyone else. Home Assistant shows the same as an update entity. Checking and installing restart the bridge into
a short update mode without Bluetooth (about 30 s for a check, 1–2 minutes for an install), and only happen while
the belt is idle and no app is connected.

See the [changelog](CHANGELOG.md) for what changed in each version.

You can also update by hand over Wi-Fi:

```bash
OTA_PASSWORD='your admin password' pio run -e esp32dev-ota -t upload --upload-port <bridge-ip>
```

or upload the `-ota.bin` for your chip from the release (or your own `.pio/build/<env>/firmware.bin`) at
`http://<bridge-ip>/update`.

## Settings

All settings live in the browser and are stored on the ESP32. Settings marked ↻ take effect after a restart;
the page offers the restart after saving.

- **Treadmill & safety** — which treadmill, maximum speed, incline and run time, auto-stop (on/off and delay), arming
  (off by default).
- **Workout** — start speed, speed and incline presets, time zone, maintenance interval.
- **Apps & watches** — app relay, name shown in apps, FTMS for apps (auto / always translate), footpod for watches.
- **Heart-rate strap** — on/off, strap picker, heart rate to apps.
- **Network** — Home Assistant (MQTT), Wi-Fi and the web password.

Update check, release channel, backup and restore are on the **Bridge** tab.

## Safety

You are controlling a moving belt from a distance. Please:

- Keep the treadmill's **safety key** attached and within reach. The console's stop button and the safety key
  always work, independent of the bridge.
- **STOP** works from the web page (also with space or Esc), tablet mode, Home Assistant and apps, without a password.
- **Auto-stop** (Settings → Treadmill & safety, off by default): when the belt was started from the bridge, it
  stops by itself if the controlling page or Home Assistant goes silent for a set time (e.g. 20 s). Turn it on if a
  phone or tablet controls the belt while nobody may be watching it. Bridges set up before version 0.16 keep it on.
- Only start the belt remotely when someone is standing on or next to the treadmill.

## Help wanted

Treadmill Bridge gets better with every treadmill, watch and app it meets. Things that would help most:

- **Your treadmill.** Does it work? Which model, which protocol, what works and what doesn't? Please file a
  [treadmill report](../../issues/new?template=treadmill_report.yml): **Bridge → Treadmill report → Make report**
  collects everything needed and opens the issue for you, also for treadmills the bridge does not support yet. Especially welcome: **WalkingPad** owners and treadmills that need "always translate".
- **Your app or watch.** Which apps and watches have you used with the bridge, and how did it go?
- **Your board.** Reports from ESP32-S3 and ESP32-C3 boards (which board, any quirks).
- **Other protocols.** Have a treadmill with yet another Bluetooth protocol? Logs from the Log tab and a
  description of the official app help a lot.
- **Translations and docs.** The web pages are in English, Dutch and German. Another language is mostly one file:
  copy `firmware/web/i18n/nl.json`, translate the right-hand side, and `python3 firmware/scripts/check_i18n.py <lang>`
  lists anything missing; then open a pull request. Guides, photos of your setup and Home Assistant dashboards and automations are welcome too.
- **Ideas.** Missing something? Open a [feature request](../../issues/new?template=feature_request.yml) or start a
  [discussion](../../discussions).

## HTTP API

Everything the dashboard does is available as a small JSON API (basic auth `admin`), e.g.
`GET /api/status`, `GET /api/history`, `GET /api/history.csv`, `GET /api/workout.tcx?start=…`,
`GET/POST /api/settings`, `GET /api/backup`, `POST /api/restore`, `POST /api/maintenance/done`,
`POST /api/control/start|stop|target|arm`. See `firmware/src/network.cpp`.

## Development

```bash
cd firmware
pio run -e esp32dev          # build
pio test -e native           # protocol unit tests on your computer
```

The code is split into small modules in `firmware/src/`: `treadmill` (BLE client), `relay` (BLE server for apps,
including the FitShow → FTMS translation), `control` (belt control and safety), `mqtt` (Home Assistant), `network` (Wi-Fi, web server, API),
`web/` (dashboard and setup page, gzipped into the firmware at build time), `stats` (counters and history), `hr` (heart-rate strap), `settings` and `health`.
The FitShow, FTMS and Improv protocol code is in `firmware/lib/`.

Every push and pull request is built and unit-tested by GitHub Actions. To release: raise `FW_VERSION` in
`firmware/platformio.ini`, add a section to [CHANGELOG.md](CHANGELOG.md) and push a tag such as `v0.15.0`. The
release workflow then builds the binaries, creates the GitHub release (which running bridges offer as an update)
and updates the web installer. A tag such as `v0.16.0-beta.1` becomes a pre-release for the beta channel only.
Platform and library versions are pinned in `platformio.ini`; raise them on purpose.

## Disclaimer

This is an independent hobby project. It is not affiliated with or endorsed by FitShow, Zwift, Kinomap or any
treadmill manufacturer. Use it at your own risk.

## License

[PolyForm Noncommercial 1.0.0](LICENSE): free for personal use, hobby projects, study and non-profit
organisations. You may change it and share it under the same terms, as long as the license and the copyright notice
stay with it. Selling it, building it into a product or any other commercial use is not allowed without permission:
open an issue to ask.

Versions up to and including 0.15.1 were released under the MIT license.
