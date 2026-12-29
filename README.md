# Treadmill Bridge

**English** · [Nederlands](docs/README.nl.md) · [Deutsch](docs/README.de.md) · [Español](docs/README.es.md) · [Italiano](docs/README.it.md) · [Polski](docs/README.pl.md) · [Português (Portugal)](docs/README.pt.md) · [Português (Brasil)](docs/README.pt-br.md)

[![Build](https://github.com/WouterJN/TreadmillBridge/actions/workflows/build.yml/badge.svg)](https://github.com/WouterJN/TreadmillBridge/actions/workflows/build.yml)
[![Latest release](https://img.shields.io/github/v/release/WouterJN/TreadmillBridge)](https://github.com/WouterJN/TreadmillBridge/releases/latest)
[![License: MIT](https://img.shields.io/github/license/WouterJN/TreadmillBridge)](LICENSE)
[![Web installer](https://img.shields.io/badge/install-from%20your%20browser-38bdf8)](https://wouterjn.github.io/TreadmillBridge/)

**The Swiss Army knife for Bluetooth treadmills.**

A €5 ESP32 that sits between your treadmill and everything else, and connects everything with everything:
training apps, Zwift over Wi-Fi, sports watches, Home Assistant, a heart-rate strap, Strava and your browser,
**all at the same time**.

Most treadmills accept one Bluetooth connection, speak one protocol, and keep their data to themselves.
Treadmill Bridge takes that one connection and shares it. It is a **bridge** (one treadmill, many listeners),
a **translator** (more than 20 treadmill protocols become standard FTMS, so Zwift and Kinomap work), a **coach**
(interval, hill and heart-rate programs, run by the bridge itself), a **remote control** (from Home Assistant, the
browser or an app), a **dashboard** (on a phone, tablet or laptop) and a **logbook** (every workout as a chart,
exported or uploaded wherever you like). No app, no cloud, no account.

![Treadmill Bridge in action: dashboard, tablet mode, programs, workout history and settings](docs/demo.gif)

![How it works: your treadmill (FTMS, FitShow, WalkingPad and 20+ other brands) and optional heart-rate strap and foot sensor connect to the bridge over Bluetooth. The bridge shares them with training apps and sports watches over Bluetooth, Zwift and any browser over Wi-Fi, Home Assistant over MQTT, and Strava and other upload services over the internet.](docs/how-it-works.svg)

## Quick start

1. **Get an ESP32 board** for a few euros ([which one?](#which-esp32-should-i-buy)) and check that your
   [treadmill is supported](#supported-treadmills).
2. **Install from your browser:** plug the board into your computer, open the
   **[web installer](https://wouterjn.github.io/TreadmillBridge/)** in Chrome or Edge, click *Install* and pick your Wi-Fi.
3. **Switch on the treadmill** and open `http://treadmill-bridge.local`. The bridge finds the treadmill by itself; in your
   training app, choose **"&lt;treadmill&gt; Bridge"**.

More detail, and the steps for Home Assistant, watches and uploads: [Getting started](#getting-started).

## What you can do with it

- **Use Zwift or Kinomap on a treadmill that doesn't support them.** FitShow, WalkingPad and other brands show up
  in your app as a standard FTMS treadmill, over Bluetooth or over Wi-Fi. **Zwift hills** (beta): the treadmill's
  incline follows the route in Zwift.
- **Train with a plan, without a phone.** Intervals, hills, a 5 km tempo run or "keep my heart rate at 130": the
  bridge runs the program and sets speed and incline itself. Import Zwift workouts and GPX routes.
- **Use your app and Home Assistant at the same time.** No more choosing who gets the one Bluetooth connection.
- **Let your watch record the real distance.** The bridge acts as a running footpod for Garmin, Polar, Coros and
  Suunto, so an indoor run gets the treadmill's exact speed instead of a guess from your wrist.
- **Get every workout into Strava** (or intervals.icu, Runalyze, SportTracks, Smashrun) automatically, and a
  message on your phone when you're done.
- **Look back.** Every workout as a chart with speed, incline, heart rate and splits per km; lifetime totals;
  TCX, FIT and CSV export. Delete the short test runs.
- **Automate your workout room.** Every value is an entity in Home Assistant: switch on a fan above 8 km/h, dim the
  lights when the belt starts, or show your yearly kilometres on a dashboard.
- **Control the belt from anywhere.** Start, stop, pause and resume, speed and incline from the web page, Home
  Assistant (scripts, buttons, voice assistants) or an app, with safety limits.
- **Turn an old tablet into a big display.** Tablet mode shows huge numbers, the program ahead and big buttons.
- **Never forget maintenance.** A reminder to lubricate the belt every few hundred kilometres or months.

## Supported treadmills

✅ = the bridge does it (also for your apps, Home Assistant and programs) · — = not over Bluetooth (on the treadmill
itself). **Read** = speed, incline, time, distance and whatever else the treadmill reports. The incline column only
applies to treadmills that have one. Whatever your treadmill speaks, your apps see a standard FTMS treadmill.

**Standard protocols**

| Treadmill | Read | Start / stop | Speed | Incline | Notes |
|---|:-:|:-:|:-:|:-:|---|
| **FTMS** (Bluetooth Fitness Machine Service, `0x1826`) | ✅ | ✅ | ✅ | ✅ |  |
| **FitShow** (service `FFF0`) | ✅ | ✅ | ✅ | ✅ | The FitShow app keeps working |
| **FitShow "SW" modules** (service `FFE0`, names like `SW5101CAI-2082`) | ✅ | ✅ | ✅ | ✅ | Switch the treadmill on first and wait a few seconds before you start |
| **Both FTMS and FitShow** | ✅ | ✅ | ✅ | ✅ | You choose which one your apps get |

<details>
<summary><b>Brand protocols: WalkingPad, KingSmith, PitPat, DeerRun, Superun, Sperax, Merach, Domyos, Spirit, Sole, Echelon, Technogym, Wahoo, Bowflex and more</b> (click for the full table)</summary>

Recognised by the treadmill's Bluetooth name or service.

| Treadmill | Read | Start / stop | Speed | Incline | Notes |
|---|:-:|:-:|:-:|:-:|---|
| **WalkingPad** — KingSmith A1, R1, R1 Pro, P1, C1 | ✅ | ✅ | ✅ | — | Newer WalkingPads speak FTMS themselves |
| **KingSmith** — C2, G1, G1 Pro, MX16, X21, X23, R2, K12 Pro, K9 | ✅ | ✅ | ✅ | — | Finds its firmware's variant by itself |
| **PitPat** — treadmills and walking pads for the PitPat app, often shown as `PitPat-T01`: **DeerRun** (Q2 Urban, Z10, Z20), **Superun / SupeRun**, **MJWW**; models BA04, BA06-B1, BA09-B, BA10-B, BA16-B | ✅ | ✅ | ✅ | ✅ | `PitPat-T01` and the BA models: from version 0.21.4 (now in beta). Close the PitPat app first. The belt keeps running when Bluetooth drops: keep its remote or safety key at hand |
| **Sperax** — RM-01, RM-02 | ✅ | ✅ | ✅ | — |  |
| **Sperax** — P3 Max | ✅ | ✅ | ✅ | ✅ |  |
| **Merach** — walking pads (e.g. T-25B) | ✅ | ✅ | ✅ | ✅ |  |
| **Merach** — treadmills (MRK-T) | ✅ | ✅ | ✅ | ✅ | Unlocked by the bridge |
| **Domyos** (Decathlon) | ✅ | ✅ | ✅ | ✅ |  |
| **Spirit** — XT385, XT485 | ✅ | ✅ | ✅ | ✅ | Speed and incline in console steps |
| **Spirit** — XT800, XT900 | ✅ | — | ✅ | ✅ | Start and stop on the console |
| **Sole** — F63, F65, F80, F85, F89, S77, TT8, ST90; Xterra, Fuel (Dyaco) | ✅ | ✅ | ✅ | — | Incline on the console |
| **Echelon** — Stride | ✅ | ✅ | ✅ | ✅ | Answers the Stride's unlock challenge |
| **Eslinker** — ESANGLINKER | ✅ | ✅ | ✅ | — | Including its pairing |
| **Eslinker** — other models | ✅ | — | — | — | Use its remote |
| **RZ_TreadMil** (Zipro) | ✅ | ✅ | ✅ | ✅ | Its belt keeps running when Bluetooth drops |
| **LJJ / Abonow** | ✅ | ✅ | ✅ | ✅ |  |
| **GFit** — Cultsport, Fitkit, Voit, RunnerT, Activio | ✅ | ✅ | ✅ | ✅ |  |
| **Focus** — EW-TM, E450 | ✅ | ✅ | ✅ | ✅ |  |
| **Pafers** | ✅ | ✅ | ✅ | ✅ | Pick it once in the treadmill picker (its bikes and rowers share the name) |
| **LifeSpan** walking desks | ✅ | ✅ | ✅ | — |  |
| **Wahoo KICKR RUN** | ✅ | ✅ | ✅ | ✅ | Every change waits for a push on the treadmill's paddle, a stop too: keep a hand on its own stop |
| **Technogym MyRun** | ✅ | ✅ | ✅ | ✅ | Unlocked by the bridge |
| **Ypoo** | ✅ | ✅ | ✅ | ✅ | Unlocked by the bridge |
| **Bowflex** — T-series (T216, T128, T6, T8J, BTX116) | ✅ | ✅ | — | — | Speed and incline on the console |
| **Nautilus / Schwinn** | ✅ | — | — | — | Their speed cannot be set over Bluetooth |
| **True / Assault / WdWay** (older True modules) | ✅ | — | — | — |  |
| **Octane Zero Runner** — ZR7, ZR8 | ✅ | — | — | — | Speed from its pace |

</details>

**Over Wi-Fi and without Bluetooth**

| Treadmill | Read | Start / stop | Speed | Incline | Notes |
|---|:-:|:-:|:-:|:-:|---|
| **ProForm / NordicTrack** with an older iFit Wi-Fi console | ✅ | — | ✅ | ✅ | Enter the console's IP address in Settings → Treadmill & safety |
| **Any treadmill** with a foot sensor (Stryd, Zwift RunPod, Polar Stride, …) | ✅ | — | — | — | Pick the sensor as the treadmill: speed, distance and time come from your foot |

Most treadmills that work with Zwift, Kinomap or the FitShow app speak one of these. Does yours not show up? See
[Treadmill not found?](#3-open-the-dashboard): one report is all that is needed to add it.

## Everything it does

**Connect**
- **Bluetooth apps** — appears as a standard FTMS treadmill named "*&lt;name&gt; Bridge*" with speed, distance,
  incline, calories, heart rate, time and (estimated) running power, and accepts start, stop, pause, target speed and
  target incline from the app. The FitShow service is passed through 1:1 as well.
- **Zwift over Wi-Fi** (optional) — the bridge also offers its FTMS treadmill over the network (Wahoo DIRCON), so
  Zwift on a laptop, Apple TV or phone finds it without Bluetooth.
- **Zwift hills** (beta, optional) — Zwift sends the route's gradient to the bridge, which sets the treadmill's
  incline: with a hill strength (50 % turns a 10 % climb into 5 %), never above your maximum incline, downhill stays
  flat.
- **Sports watches** (optional) — Bluetooth running footpod (Running Speed and Cadence) with speed, distance and cadence.
- **Home Assistant** — MQTT auto-discovery: a device with sensors, controls, statistics, programs, maintenance and a
  firmware update entity. Nothing to configure in YAML.
- **Heart-rate strap** (optional) — any strap or watch with standard Bluetooth heart rate. Shown everywhere, used
  by heart-rate programs and, if you like, passed on to your apps.
- **Foot sensor** (optional) — Stryd, Zwift RunPod, Polar Stride or another Bluetooth running sensor next to the
  treadmill: cadence in the dashboard and Home Assistant, and Stryd's measured power instead of the estimate.

**Train**
- **Programs** — the bridge runs them itself, so they keep going when the phone locks. Steps by time or distance,
  ramps (`10:00 6-8 2-6`), repeats, and heart-rate steps. Write them in a simple text format with a live preview,
  or import a **Zwift workout** (`.zwo`), a **GPX route** (its hills become incline steps) or an XML `<row>` list.
  Twelve examples are included: intervals, hill walk, pyramid, run/walk for beginners, fat-burn walk, 12 % incline
  walk, hill intervals, progression run, 5 km tempo, 10 km steady, heart rate 130 and zone 2.
- **Heart-rate mode** — pick a target heart rate (and a maximum speed); the bridge adjusts the speed every 10 seconds.
- **Incline strength** — scales the incline of every program (handy for steep GPX routes): 50 % makes a 10 % hill 5 %.
- **Your changes hold** (optional) — change the speed or incline during a program, on the treadmill or anywhere
  else, and the program leaves it until the next step.
- **After a program** — the belt stops, or runs on at a speed you choose until you press STOP.
- **For Garmin** — download a program as a Garmin workout (`.fit`, repeats kept as repeats, incline in the step
  names) and copy it to the watch's `GARMIN/NewFiles` folder over USB.
- **On the dashboard** — the whole program as a profile (speed, incline, heart-rate zones) with what you actually
  ran drawn over it, where you are, the next three steps and the time left, with Skip and End. Tap the chart to zoom
  in on the next 8 minutes; in the last 10 seconds of a step it counts down to the next one. The same strip in tablet
  mode.
- **Running power** — an estimate from speed, incline and your weight, for apps, Home Assistant and the dashboard.

**See**
- **Web dashboard** — live workout view, controls, programs, speed/incline/heart-rate graph, statistics, log and
  settings. Works on a phone, tablet or desktop, and installs nothing. Live data is pushed to the page (WebSocket),
  with polling as a fallback.
- **Tablet mode** — full screen with huge numbers, the program ahead, a big STOP button, your speed presets and speed
  and incline buttons. Keeps the screen on while you train. Also fits a phone.
- **In your language** — English, Dutch (Nederlands), German (Deutsch), Spanish (Español), Italian (Italiano), Polish (Polski) and
  Portuguese (Português, for Portugal and Brazil); it follows your device, or pick one under Settings → Language & time.
- **Extra values appear automatically** when your treadmill reports them: average speed, elevation gain, kcal/h,
  MET, remaining time, power, machine and training status.

**Remember and share**
- **Workout history** — the last 50 workouts. Open any of them as a **chart** (speed, incline, heart rate; point at
  it for the values) with a summary and **splits per km**. Delete a workout you don't want, such as a short test run.
- **Lifetime statistics** — total km, calories, time, steps and workouts, kept in the ESP32's flash. Every workout
  counts, whether started from the bridge, Home Assistant, an app or the console. Deleting a workout leaves the totals
  alone (Home Assistant's statistics never go backwards); adjust them by hand if you like.
- **Export** — every workout as **TCX** and **FIT** (time, distance, speed, incline, heart rate), the history as CSV.
- **Automatic uploads** — **Strava**, **intervals.icu**, **Runalyze**, **SportTracks** and **Smashrun**, or your
  own **webhook** (a JSON summary). Failed uploads are retried; the history shows the status per service.
- **Notifications** — a summary on your phone after each workout via **ntfy**, **Pushover** or **Telegram**.
- **Maintenance reminder** — every so many km or days, on the dashboard and in Home Assistant with a
  "Maintenance done" button.

**Stay safe**
- **STOP is always available**, without a password, from every screen, Home Assistant and apps (a few treadmills can
  only be stopped on the treadmill itself: see [Safety](#safety)).
- **A calm start** — a new workout never takes over the speed or incline of the last one: it begins at your start speed
  and without incline, unless you choose something else first or start a program.
- **Pause and resume** — pause keeps the workout; resume continues at the same speed and incline, also when you had
  changed them on the treadmill's own buttons.
- **Optional automatic stop** when the page or Home Assistant controlling the belt goes silent (off by default).
- **Limits** for speed (up to 25 km/h), incline (up to 40 %) and run time; speed and incline also never go above what
  the treadmill itself reports. Programs obey them too.
- **Optional arming**: a remote start only works shortly after "Arm".
- **Protected** — the web pages ask for a password (you can switch that off), with a waiting time after a wrong one, and
  commands that another website sends through your browser are refused.
- **Automatic return to the previous firmware** after repeated crashes.

**Easy to run**
- **Install from the browser** — the [web installer](https://wouterjn.github.io/TreadmillBridge/) flashes the
  ESP32 and sets up Wi-Fi in one go. No tools, no code.
- **Updates from GitHub** — weekly check, one-click install from the dashboard or Home Assistant, with a stable
  and a beta channel.
- **Wi-Fi that looks after itself** — the bridge picks the strongest access point of your network at the start, moves to
  another one when that disappears, and connects again when your MQTT broker stays out of reach, but never while someone
  is training.
- **Simulated treadmill** — try the page, programs, apps and Home Assistant without a belt.
- **Treadmill report** — one click collects what the bridge sees over Bluetooth and opens a GitHub issue.
- **Backup and restore** — all settings and counters in one file.

## Screenshots

![Workout dashboard with a program running](docs/screenshots/workout.png)

| Programs | Tablet mode |
|---|---|
| ![Programs and the editor](docs/screenshots/programs.png) | ![Tablet mode](docs/screenshots/tablet.png) |

![One past workout: chart, summary and splits per km](docs/screenshots/workout-chart.png)

| Stats & history | Graph |
|---|---|
| ![Stats](docs/screenshots/stats.png) | ![Graph](docs/screenshots/graph.png) |

| Settings | Bridge & firmware |
|---|---|
| ![Settings](docs/screenshots/settings.png) | ![Bridge](docs/screenshots/bridge.png) |

| Log | Phone |
|---|---|
| ![Log](docs/screenshots/log.png) | <img src="docs/screenshots/mobile.png" width="300" alt="Phone view"> |

## What you need

- An ESP32 board with Bluetooth LE and at least 4 MB flash, powered by USB: an **ESP32-S3 with PSRAM**
  (recommended), a classic **ESP32** (DevKit, ESP32-PICO, …) or an **ESP32-C3**. These cost a few euros. See
  [Which ESP32 should I buy?](#which-esp32-should-i-buy)
- A treadmill from [the list above](#supported-treadmills), or any treadmill plus a Bluetooth foot sensor.
- Chrome or Edge on a computer for the web installer (or [PlatformIO](https://platformio.org/) to build it yourself).
- Optional: Home Assistant with an MQTT broker (e.g. the Mosquitto app), a heart-rate strap, a foot sensor,
  accounts for the upload services you want.

### Which ESP32 should I buy?

**Recommended: an ESP32-S3 board with PSRAM** — search for "ESP32-S3 DevKitC-1 N16R8" (or "N8R2"). The classic
ESP32 and the ESP32-C3 work too; search for the name in your favourite shop:

| Board | Search for | Memory | Good to know |
|---|---|---|---|
| **ESP32-S3 DevKit** (recommended) | "ESP32-S3 DevKitC-1 N16R8" or "ESP32-S3-WROOM-1 N8R2" | 512 kB RAM in the chip, plus 8 MB (R8) or 2 MB (R2) PSRAM and 16 or 8 MB flash on the module | The most memory, the most free space in the firmware (about 19 % of the app slot free, against 13 % on the classic ESP32), Bluetooth 5, usually USB-C. R8 boards: use the installer's button for 8 MB PSRAM. |
| **ESP32 DevKit** (classic ESP32) | "ESP32 DevKitC", "ESP32-WROOM-32 development board" | 520 kB RAM in the chip, usually 4 MB flash, no PSRAM | Cheap and everywhere, dual core, good antenna. Fine for everything the bridge does today. |
| **ESP32-C3 mini board** | "ESP32-C3 SuperMini" | 400 kB RAM in the chip, 4 MB flash | Tiny and very cheap, single core. Its small antenna has less range: keep it within a few metres of the treadmill. |

Why the S3 with PSRAM: the RAM *inside* the chip is about the same on the S3 and the classic ESP32; the extra memory
is the PSRAM and flash on the module ("N16R8" = 16 MB flash, 8 MB PSRAM). All features work on all three boards,
within a 4 MB flash layout. When the board has PSRAM, the bridge finds it by itself at start: large buffers, and on
the S3 also the Bluetooth buffers, move there. That leaves more of the chip's own RAM for HTTPS, which must stay
there; uploads to intervals.icu and Runalyze then more often run without a restart. The PSRAM type is fixed in the
firmware file: S3 modules with 8 MB PSRAM (R8) use *octal* PSRAM and have their own install button and file
(`treadmill-bridge-esp32s3-octal-…`); the normal S3 file is for 2 MB PSRAM (R2) and boards without PSRAM. Both files
run on every S3 board, only the PSRAM would stay unused. The dashboard (Bridge tab) shows how much PSRAM the bridge
found.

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
and write it at address `0x0` with `esptool.py write_flash 0x0 <file>`:

| Chip | File |
|---|---|
| Classic ESP32 | `treadmill-bridge-full.bin` |
| ESP32-S3 | `treadmill-bridge-esp32s3-full.bin` |
| ESP32-S3 with 8 MB PSRAM (R8) | `treadmill-bridge-esp32s3-octal-full.bin` |
| ESP32-C3 | `treadmill-bridge-esp32c3-full.bin` |

**Or build it yourself** with PlatformIO:

```bash
git clone https://github.com/WouterJN/TreadmillBridge.git
cd TreadmillBridge/firmware
pio run -e esp32dev -t upload      # first time over USB (esp32s3, esp32s3-octal or esp32c3 for those chips)
```

No configuration file is needed: everything is set in the browser.
(If you prefer, copy `include/secrets.example.h` to `include/secrets.h` to pre-fill Wi-Fi, password and MQTT.)

### 2. Connect to Wi-Fi

(Already done if you used the web installer.) On first start the bridge opens the open hotspot
**`TreadmillBridge-XXXX`**. Join it with your phone; the setup page opens by itself (otherwise browse to
`http://192.168.4.1/setup`). Pick your network, enter its password and choose an **admin password** (8 to 64
characters) for the web pages.
The bridge then connects and shows its IP address.

If the bridge cannot reach Wi-Fi for 45 seconds later on, the hotspot comes back so you can fix it.
The hotspot is open, so on it the password is always asked, also when you switched the web login off.

### 3. Open the dashboard

Browse to `http://treadmill-bridge.local` or the bridge's IP and log in as **`admin`** with your password.
The pages use plain `http://`, so your password and backup files travel unencrypted: keep the bridge on your own
network and do not make it reachable from the internet.
Switch on the treadmill: the bridge finds it by itself. With more treadmills around, it takes the one it was connected
to before, otherwise the one with the strongest signal. To fix the choice, pick yours under
**Settings → Treadmill & safety → Find**.

**Treadmill not found?** Make sure it is switched on and not connected to its own app or another phone. If it still
does not show up, it may use a protocol the bridge does not know yet: open **Bridge → Treadmill report**, press
**Make report** (and **Look inside a device…** to let the bridge list your treadmill's Bluetooth services) and send it
with **Open a GitHub issue**. That is all that is needed to add support for it.

### 4. Home Assistant

Under **Settings → Home Assistant** enter your broker, user and password, save and restart.
A **Treadmill Bridge** device appears in Home Assistant with all entities, among them:

| Type | Entities |
|---|---|
| Sensors | speed, incline, distance, workout time, calories, steps, pace, heart rate, running power, treadmill state, program |
| Lifetime | total distance, total calories, total time, total steps, workouts, last workout |
| Problem | problem (fault / safety key / sleep), fault code |
| Control | start, stop, pause, resume buttons; target speed and target incline numbers; "Arming required" switch (plus "Control armed" while arming is required) |
| Maintenance | distance and days until maintenance, maintenance due, "maintenance done" button |
| Firmware | update entity: shows a new release and installs it |
| Health | IP address, Wi-Fi signal, uptime, free memory, firmware, restart reason, restart button |

The lifetime counters are `total_increasing` sensors, so Home Assistant can show them per day, week or month in
a statistics graph, or you can add **utility meter** helpers such as "km today" and "km this week".

### 5. Apps

In your training app, connect to **"&lt;treadmill&gt; Bridge"** instead of the treadmill itself:

- **FTMS apps** (Zwift, Kinomap and others that support Bluetooth treadmills): pick the bridge as your
  treadmill. Speed, distance and incline come in live; apps that control the treadmill can set speed and incline.
- **FitShow app**: works as before with a treadmill that speaks FitShow. With other treadmills, use an FTMS app.

Home Assistant keeps reading along, and can adjust speed and incline during an app workout.
Under **Settings → Apps & watches → FTMS for apps** you choose whether apps get the treadmill's own FTMS ("auto")
or FTMS translated from FitShow ("always translate", useful when a treadmill's own FTMS is limited).

### 6. Sports watch (optional)

Turn on **Settings → Apps & watches → Footpod for watches**, save and restart. On the watch, add a sensor of type
*foot pod* (Garmin: *Sensors & Accessories → Add → Foot Pod*), pick the bridge and set the speed and distance
source to the foot pod. Then start an *indoor run* or *treadmill* activity. Watches that only support ANT+
footpods, and the Apple Watch, cannot use it.

The bridge only shows up while it is connected to the treadmill, so switch that on first. If a watch connects and
drops out again, remove the sensor from the watch and pair it once more. A connected watch leaves Start, programs and
Home Assistant free to run the belt.

The ESP32 holds at most 3 Bluetooth connections at once: the treadmill, plus two of app, watch, heart-rate strap
and foot sensor.

### 7. Programs

Open the **Programs** tab. Press **Start** next to a program, or **Edit** to see and change it; **New** starts an
empty one, and **Import a file** reads a `.zwo`, `.gpx`, `.xml` or `.txt`. The preview next to the editor shows the profile
and any mistakes while you type. A program line is a duration or distance, a speed and an optional incline:

```
name: Hills and intervals
5:00 5 1            5 minutes at 5 km/h, 1 % incline
repeat 6
 1:00 9             six times 1 minute at 9 km/h …
 2:00 5.5           … and 2 minutes at 5.5 km/h
end
10:00 6-8 2-6       a ramp: from 6 to 8 km/h and from 2 to 6 %
1km 10              one kilometre at 10 km/h
20:00 hr 135 max 8  20 minutes at heart rate 135, never faster than 8 km/h
5:00 4.5 0
```

The full format is under **Format** below the editor. A running program shows on the Workout tab, in tablet mode and
in Home Assistant; Start, STOP, pause and the limits work as always, and at the end the belt stops.

### 8. Uploads and notifications (optional)

Under **Settings → Uploads & sharing**, open a service and follow its steps:

- **Strava** — create your own Strava API application, enter its client ID and secret and press *Connect*. Since
  June 2026 Strava only lets people with a paid Strava subscription create an API application; intervals.icu and
  Runalyze work with a free account.
- **intervals.icu** and **Runalyze** — paste your personal API key or token.
- **SportTracks** and **Smashrun** — ask the service for API credentials, then *Connect*.
- **Webhook** — any URL that accepts a JSON summary (for example a Home Assistant webhook or n8n).
- **Notification** — ntfy (topic), Pushover (user and app token) or Telegram (bot token and chat ID).

Every workout of 1 minute or longer is uploaded about 2 minutes after the belt stops, once no app is connected.
intervals.icu, Runalyze, ntfy.sh and `http://` addresses on your own network are normally sent while the bridge keeps
running. The others (Strava, SportTracks, Smashrun, Pushover, Telegram and `https://` webhooks) need more memory: the
bridge restarts into a short upload mode, about 30 s without Bluetooth.

### 9. Zwift over Wi-Fi (optional)

Turn on **Settings → Apps & watches → Zwift over Wi-Fi**, save and restart. In Zwift's pairing screen the bridge
appears as a treadmill on the network (on the same Wi-Fi as Zwift), next to any Bluetooth devices. Rouvy and MyWhoosh
can find it the same way. It needs the app relay (same settings section, on by default).

### 10. Zwift hills (beta, optional)

Turn on **Settings → Apps & watches → Zwift hills**, set the **hill strength**, save and restart. Pair the bridge in
Zwift over Bluetooth as your run speed source and, if Zwift offers it, as controllable device. While you run, the
dashboard shows Zwift's gradient and the incline it set. Zwift decides which accounts get incline control (at the
moment a Zwift subscription). This feature is new: please share how it works with your treadmill in a
[treadmill report](../../issues/new?template=treadmill_report.yml) or a [discussion](../../discussions).

### Tablet mode

Tap **Tablet** in the menu, or open `http://treadmill-bridge.local/#tablet` (handy as a home-screen bookmark).
Tablet mode asks your phone or tablet to keep its screen on for as long as it is open. Opened from a bookmark, it may
need one tap on the screen first. If your device still switches the screen off, for example because it is saving power,
set its own screen timeout to "never" while you train.

### Updates

The bridge checks GitHub for a new release every Sunday night, or later when it was switched off then (after a few
minutes in which nobody uses it). Under **Bridge → Firmware** you can check now,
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

All settings live in the browser and are stored on the ESP32. Settings with a **restart** label take effect
after a restart; the page offers it after saving. The search field at the top finds a setting by name or description.

- **Treadmill** — *Treadmill & safety*: which treadmill (or a ProForm / NordicTrack Wi-Fi console), maximum
  speed (up to 25 km/h), incline (up to 40 %) and run time, auto-stop, arming.
  *Workout*: start speed, speed and incline presets, maintenance interval, programs (threshold speed for Zwift
  workouts, incline strength, your changes hold) and running power (body weight).
- **Connections** — *Apps & watches*: app relay, name in apps, FTMS for apps, footpod, Zwift over Wi-Fi,
  Zwift hills (beta) and hill strength.
  *Sensors*: heart-rate strap (picker, heart rate to apps) and foot sensor (picker). *Home Assistant*: MQTT broker and login.
- **Uploads & sharing** — Strava, intervals.icu, Runalyze, SportTracks, Smashrun, webhook and notification, each
  with its status.
- **System** — Wi-Fi, web login and password, language and time zone, and *Debug*: debug tools for finding problems
  (a Debug card on the Bridge tab with raw data and a read-only FitShow command, and every raw treadmill message in
  the log), and a **simulated treadmill** to try the page, programs, apps and Home Assistant without a belt (it turns
  itself off when the bridge loses power).

Update check, release channel, treadmill report, backup and restore are on the **Bridge** tab.

## Safety

You are controlling a moving belt from a distance. Please:

- Keep the treadmill's **safety key** attached and within reach. The console's stop button and the safety key
  always work, independent of the bridge.
- **STOP** works from the web page (also with space or Esc), tablet mode, Home Assistant and apps, without a password.
- **Some treadmills cannot be stopped by the bridge.** Where the [table](#supported-treadmills) shows — under
  *Start / stop*, STOP, auto-stop and the run-time limit have no effect on the belt: use the console. A **Wahoo KICKR
  RUN** waits for a push on its paddle before it stops.
- **Auto-stop** (Settings → Treadmill & safety, off by default): when the belt was started from the bridge, it
  stops by itself if the controlling page or Home Assistant goes silent for a set time (e.g. 20 s). Turn it on if a
  phone or tablet controls the belt while nobody may be watching it. Bridges set up before version 0.16 keep it on.
- Only start the belt remotely when someone is standing on or next to the treadmill.

## Help wanted

Treadmill Bridge gets better with every treadmill, watch and app it meets. Things that would help most:

- **Your treadmill.** Does it work? Which model, which protocol, what works and what doesn't? Please file a
  [treadmill report](../../issues/new?template=treadmill_report.yml): **Bridge → Treadmill report → Make report**
  collects everything needed and opens the issue for you, also for treadmills the bridge does not support yet.
  Especially welcome: owners of the brands in the list above, and treadmills that need "always translate".
- **Your app or watch.** Which apps and watches have you used with the bridge, and how did it go?
- **Your board.** Reports from ESP32-S3 and ESP32-C3 boards (which board, any quirks).
- **Other protocols.** Have a treadmill with yet another Bluetooth protocol? Logs from the Log tab and a
  description of the official app help a lot.
- **Translations and docs.** The web pages are in English, Dutch, German, Spanish, Italian, Polish and Portuguese (Portugal and
  Brazil). Something that sounds wrong in your language? Corrections are welcome: the texts are in `firmware/web/i18n`.
  Another language is mostly one file: copy `nl.json` there, translate the right-hand side, and
  `python3 firmware/scripts/check_i18n.py <lang>` lists anything missing; then open a pull request. This page
  is available in the same languages, shortened, as `docs/README.<lang>.md`. Guides, photos of your setup and Home
  Assistant dashboards and automations are welcome too.
- **Ideas.** Missing something? Open a [feature request](../../issues/new?template=feature_request.yml) or start a
  [discussion](../../discussions).

## HTTP API

Everything the dashboard does is available as a small JSON API (basic auth `admin`), for example:

| | |
|---|---|
| Status | `GET /api/status`, `GET /api/log?since=` |
| Control | `POST /api/control/start`, `stop` (`?pause=1` to pause), `resume`, `target?speed=&incline=` (leave one out to keep it as it is), `heartbeat` (send it regularly when auto-stop is on), `arm`, `disarm` |
| History | `GET /api/track` (the current workout), `/api/history`, `/api/history.csv`, `/api/workout.json?start=`, `/api/workout.tcx?start=`, `/api/workout.fit?start=`, `POST /api/history/delete?start=` |
| Programs | `GET /api/programs`, `GET/POST /api/program?id=`, `GET /api/program/steps?id=`, `GET /api/program.fit?id=` (Garmin workout), `POST /api/program/start?id=` (or `hr=&max=`), `/skip`, `/end`, `/delete` |
| Live | `GET /api/live/token`, then a WebSocket on port 81 (`ws://<bridge>:81/?t=<token>`): `S` + status JSON every second, `L` + log lines |
| Settings | `GET/POST /api/settings`, `GET /api/backup`, `POST /api/restore`, `POST /api/maintenance/done` |

See `firmware/src/web.cpp` and `firmware/src/program.cpp`.

## Development

```bash
cd firmware
pio run -e esp32dev          # build
pio test -e native           # tests on your computer: protocols, programs, belt control, apps, workouts
```

The code is split into small modules in `firmware/src/`: `treadmill` (BLE client and the brand protocols), `relay` (BLE
server for apps, including the translation to FTMS), `dircon` (Zwift over Wi-Fi), `control` (belt control and safety),
`program` (programs and heart-rate mode), `mqtt` (Home Assistant), `network` (Wi-Fi, hotspot, mDNS, OTA), `web` (web
server and API), `stats` (counters, history and tracks), `strava` (uploads and notifications), `live` (WebSocket push),
`hr` (heart-rate strap), `pod` (foot sensor), `wifitm` (iFit Wi-Fi consoles), `improv_serial` (Wi-Fi setup from the web
installer), `fwupdate` (updates from GitHub), `ca` (root certificates), `settings`, `log` and `health`. `web/` holds the
dashboard and setup page, gzipped into the firmware at build time, with the translations in `web/i18n/`. Protocol and
format code lives in `firmware/lib/` (FitShow, FTMS, WalkingPad, Brands, Safety, Dircon, Workout, Improv, Simulator, and
TCX/FIT export in BridgeUtil), all covered by unit tests. To try a change without a treadmill, turn on the simulated
treadmill under Settings → System → Debug.

Every push and pull request is built, unit-tested, fuzzed and statically analysed by GitHub Actions. To release: raise
`FW_VERSION` in `firmware/platformio.ini`, add a section to [CHANGELOG.md](CHANGELOG.md) and push a tag such as
`v0.18.0`. The release workflow then builds the binaries, creates the GitHub release (which running bridges offer as
an update) and updates the web installer. A tag such as `v0.18.0-beta.1` becomes a pre-release for the beta channel
only. Platform and library versions are pinned in `platformio.ini`; raise them on purpose.

## Disclaimer

This is an independent hobby project. It is not affiliated with or endorsed by FitShow, Zwift, Kinomap, Strava or
any treadmill manufacturer. All product names are trademarks of their owners. Use it at your own risk.

## License

[MIT](LICENSE)
