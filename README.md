# Treadmill Bridge

[![Build](https://github.com/WouterJN/TreadmillBridge/actions/workflows/build.yml/badge.svg)](https://github.com/WouterJN/TreadmillBridge/actions/workflows/build.yml)
[![Latest release](https://img.shields.io/github/v/release/WouterJN/TreadmillBridge)](https://github.com/WouterJN/TreadmillBridge/releases/latest)
[![License: MIT](https://img.shields.io/github/license/WouterJN/TreadmillBridge)](LICENSE)
[![Web installer](https://img.shields.io/badge/install-from%20your%20browser-38bdf8)](https://wouterjn.github.io/TreadmillBridge/)

**An ESP32 that connects any Bluetooth treadmill to Home Assistant — and lets your training apps keep working.**

Works with **FTMS treadmills** (the standard Bluetooth *Fitness Machine Service* used by most modern treadmills)
and with treadmills that use the **FitShow** protocol. Most treadmills accept only one Bluetooth connection at a
time: either your training app or your smart home, never both. Treadmill Bridge sits in the middle: it connects
to the treadmill, shows up as a treadmill for your app (Zwift, Kinomap, QZ, FitShow, …) and reports everything to
Home Assistant over MQTT. It also has its own web dashboard, keeps lifetime statistics and can add a heart-rate
strap.

![Workout dashboard](docs/screenshots/workout.png)

```
                                                       ┌─►  FTMS apps (Zwift, Kinomap, QZ, …)
 Treadmill  ◄── BLE ──►  ESP32 Treadmill Bridge  ◄─BLE─┤
 (FTMS and/or FitShow)         │                       └─►  FitShow app
                               ├── MQTT ──►  Home Assistant (auto-discovery)
                               ├── Wi-Fi ─►  Web dashboard
                               └── BLE ◄──  Heart-rate strap (optional)
```

## Supported treadmills

| Your treadmill speaks | What the bridge does |
|---|---|
| **FTMS** (Bluetooth Fitness Machine Service, `0x1826`) | Reads and controls it over FTMS, and passes FTMS through 1:1 to your app |
| **FitShow** (service `FFF0`) | Reads and controls it over FitShow, **and translates it to FTMS**, so FTMS-only apps such as Zwift and Kinomap work with it too |
| **Both** | Uses both; you choose whether apps get the treadmill's own FTMS or the translated version |
| **WalkingPad** (KingSmith, older models such as A1, R1, P1, C1; service `FE00`) | Reads and controls the pad, and translates it to FTMS for your apps. Newer WalkingPads speak FTMS themselves |

WalkingPad support is new: please share how it works with your model in a
[treadmill report](../../issues/new?template=treadmill_report.yml).

## Features

- **FTMS for every app** — the bridge appears as a standard FTMS treadmill named "*&lt;name&gt; Bridge*", with
  speed, distance, incline, calories, heart rate and time, and accepts start, stop, pause, target speed and
  target incline from the app. Treadmills without FTMS get it translated from FitShow.
- **FitShow app** — the FitShow service is passed through 1:1 as well, so the FitShow app keeps working.
- **Home Assistant** via MQTT auto-discovery: speed, incline, distance, time, calories, steps, pace, heart rate,
  treadmill state and faults — plus control (start, stop, pause, target speed and incline).
- **Web dashboard** — live workout view with big speed read-out, controls, speed/incline/heart-rate graph, log
  and settings. Works on a phone, tablet or desktop.
- **Lifetime statistics** — total km, calories, time, steps and workouts, kept in the ESP32's flash. Every workout
  counts, whether started from the bridge, Home Assistant, an app or the console.
- **Workout history** — last 50 workouts with date and time, downloadable as CSV. The last 30 workouts can
  also be downloaded as a **TCX file** (time, distance, speed, heart rate) for Strava, Garmin Connect and others.
- **Footpod for sports watches** (optional) — the bridge also acts as a Bluetooth running footpod, so a Garmin,
  Polar, Coros or Suunto watch records the treadmill's exact speed and distance instead of guessing from your wrist.
- **Tablet mode** — a full-screen view with huge numbers, a big STOP button and speed buttons, for a tablet or
  phone on the treadmill.
- **Heart-rate strap** (optional) — any strap or watch with standard Bluetooth heart rate. Optionally the bridge
  passes the strap's heart rate on to your apps (off by default).
- **Maintenance reminder** — e.g. "lubricate the belt" every 300 km or 90 days (adjustable), on the dashboard
  and in Home Assistant with a "Maintenance done" button.
- **Extra sensors appear automatically** when your treadmill reports them: average speed, elevation gain,
  kcal/h, MET, remaining time, power, machine and training status.
- **Easy setup** — Wi-Fi setup hotspot with captive portal, treadmill picker, all settings in the browser.
- **Updates from GitHub** — the bridge checks for a new release weekly (or on demand) and installs it with one
  click, from the dashboard or as an update entity in Home Assistant.
- **Backup and restore** — all settings (and optionally the lifetime counters) in one file.
- **Safety built in** — STOP always works without a password, the belt stops when the controlling page or
  Home Assistant goes silent, optional "arming" before a remote start, speed and incline limits, and an
  automatic return to the previous firmware after repeated crashes.

## Screenshots

| Graph | Stats & history |
|---|---|
| ![Graph](docs/screenshots/graph.png) | ![Stats](docs/screenshots/stats.png) |

| Tablet mode |
|---|
| ![Tablet mode](docs/screenshots/tablet.png) |

| Bridge & firmware | Log |
|---|---|
| ![Bridge](docs/screenshots/bridge.png) | ![Log](docs/screenshots/log.png) |

| Settings |
|---|
| ![Settings](docs/screenshots/settings.png) |

<p align="center"><img src="docs/screenshots/mobile.png" width="300" alt="Phone view"></p>

## What you need

- An ESP32 board with Bluetooth LE and at least 4 MB flash, powered by USB: a classic **ESP32** (DevKit,
  ESP32-PICO, …), an **ESP32-S3** or an **ESP32-C3**.
- A Bluetooth treadmill that speaks **FTMS** (most treadmills that work with Zwift, Kinomap or similar apps),
  **FitShow** (treadmills that work with the FitShow app) or a **WalkingPad**.
- Chrome or Edge on a computer for the web installer (or [PlatformIO](https://platformio.org/) to build it yourself).
- Optional: Home Assistant with an MQTT broker (e.g. the Mosquitto app).

## Getting started

### 1. Flash the firmware

**Easiest:** open the **[web installer](https://wouterjn.github.io/TreadmillBridge/)** in Chrome or Edge, connect
the ESP32 with a USB cable and click *Install*. Right after installing it asks for your Wi-Fi network and opens the
bridge's setup page, so you can skip step 2.

**Or** download `treadmill-bridge-full.bin` from the [latest release](../../releases/latest) and write it to the
ESP32 at address `0x0` with `esptool.py write_flash 0x0 treadmill-bridge-full.bin`.

**Or build it yourself** with PlatformIO:

```bash
git clone <this repository>
cd TreadmillBridge/firmware
pio run -e esp32dev -t upload      # first time over USB
```

No configuration file is needed: everything is set in the browser.
(If you prefer, copy `include/secrets.example.h` to `include/secrets.h` to pre-fill Wi-Fi, password and MQTT.)

### 2. Connect to Wi-Fi

(Already done if you used the web installer.) On first start the bridge opens the open hotspot **`TreadmillBridge-XXXX`**. Join it with your phone; the setup
page opens by itself (otherwise browse to `http://192.168.4.1/setup`). Pick your network, enter its password and
choose an **admin password** for the web pages. The bridge then connects and shows its IP address.

If the bridge cannot reach Wi-Fi for 45 seconds later on, the hotspot comes back so you can fix it.

### 3. Open the dashboard

Browse to `http://treadmill-bridge.local` or the bridge's IP and log in as **`admin`** with your password.
Switch on the treadmill: the bridge finds it by itself. With more treadmills around, choose yours under
**Settings → Bluetooth → Show treadmills found**.

### 4. Home Assistant

Under **Settings → Home Assistant (MQTT)** enter your broker, user and password, save and restart.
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
- **Sports watch as footpod**: turn on **Settings → Bluetooth → Footpod for watches** and restart. On the watch,
  add a sensor of type *foot pod* (Garmin: *Sensors & Accessories → Add → Foot Pod*), pick the bridge and set the
  speed and distance source to the foot pod. Start an *indoor run* or *treadmill* activity. Watches that only
  support ANT+ footpods, and the Apple Watch, cannot use it.

The ESP32 holds at most 3 Bluetooth connections at once: the treadmill, plus two of heart-rate strap, app and
watch.
Home Assistant keeps reading along, and can adjust speed and incline during an app workout.
Under **Settings → Bluetooth → FTMS for apps** you choose whether apps get the treadmill's own FTMS ("auto") or
FTMS translated from FitShow ("always translate", useful when a treadmill's own FTMS is limited).

### Updates

The bridge checks GitHub for a new release every Sunday night (turn this off under **Settings → Updates and
backup**). Under **Bridge → Firmware** you can check now and install with one click; Home Assistant shows the
same as an update entity. Checking and installing restart the bridge into a short update mode without Bluetooth
(about 30 s for a check, 1–2 minutes for an install), and only happen while the belt is idle and no app is
connected. Choose the **beta** channel to also get pre-releases before everyone else.

See the [changelog](CHANGELOG.md) for what changed in each version.

You can also update by hand over Wi-Fi:

```bash
OTA_PASSWORD='your admin password' pio run -e esp32dev-ota -t upload --upload-port <bridge-ip>
```

or upload `treadmill-bridge-ota.bin` from the release (or your own `.pio/build/esp32dev/firmware.bin`) at
`http://<bridge-ip>/update`.

## Settings

All settings live in the browser (**Settings** tab) and are stored on the ESP32:

- **Control** — arming on/off (off by default), maximum speed and incline (never above what the treadmill reports itself),
  maximum run time, start speed, auto-stop delay, speed and incline presets.
- **Bluetooth** — name shown in apps, app relay on/off, FTMS for apps (auto / always translate), fixed treadmill
  address.
- **Heart-rate strap** — on/off, strap picker, and heart rate to apps (on/off).
- **Bluetooth** also has **Footpod for watches** (on/off).
- **Maintenance** — interval in km and days (0 = off).
- **Updates and backup** — weekly update check on/off, release channel (stable / beta), download a backup file,
  restore from it.
- **Clock** — time zone for the workout history (time comes from your router or `pool.ntp.org`).
- **Home Assistant (MQTT)**, **Wi-Fi** and **web login**.

## Safety

You are controlling a moving belt from a distance. Please:

- Keep the treadmill's **safety key** attached and within reach. The console's stop button and the safety key
  always work, independent of the bridge.
- **STOP** works from the web page (also with space or Esc), Home Assistant and apps, without a password.
- When the belt was started from the bridge, it stops by itself when the controlling page or Home Assistant is
  silent for the auto-stop delay (default 20 s).
- Only start the belt remotely when someone is standing on or next to the treadmill.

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

Found a problem or got the bridge working with your treadmill? Please [open an issue](../../issues/new/choose).

## Disclaimer

This is an independent hobby project. It is not affiliated with or endorsed by FitShow, Zwift, Kinomap or any
treadmill manufacturer. Use it at your own risk.

## License

[MIT](LICENSE)
