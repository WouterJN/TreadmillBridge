# Treadmill Bridge

**An ESP32 that connects your Bluetooth treadmill to Home Assistant — while you keep using the FitShow app.**

Most treadmills accept only one Bluetooth connection at a time: either the app or your smart home, never both.
Treadmill Bridge sits in the middle. It connects to the treadmill, re-advertises it for the FitShow app, and
reports everything to Home Assistant over MQTT. It also has its own web dashboard, keeps lifetime statistics
and can add a heart-rate strap.

![Workout dashboard](docs/screenshots/workout.png)

```
 Treadmill  ◄── BLE ──►  ESP32 Treadmill Bridge  ◄── BLE ──►  FitShow app
 (FitShow / FTMS)              │
                               ├── MQTT ──►  Home Assistant (auto-discovery)
                               ├── Wi-Fi ─►  Web dashboard
                               └── BLE ◄──  Heart-rate strap (optional)
```

## Features

- **Works with FitShow and FTMS treadmills** — the FitShow protocol (service `FFF0`) and the standard
  Bluetooth Fitness Machine Service (`0x1826`).
- **FitShow app relay** — the bridge appears in the app as "*&lt;name&gt; Bridge*" and passes data and commands
  through 1:1, so the app keeps working as before.
- **Home Assistant** via MQTT auto-discovery: speed, incline, distance, time, calories, steps, pace, heart rate,
  treadmill state and faults — plus control (start, stop, pause, target speed and incline).
- **Web dashboard** — live workout view with big speed read-out, controls, speed/incline/heart-rate graph, log
  and settings. Works on a phone, tablet or desktop.
- **Lifetime statistics** — total km, calories, time, steps and workouts, kept in the ESP32's flash. Every workout
  counts, whether started from the bridge, Home Assistant, the app or the console.
- **Workout history** — last 50 workouts with date and time, downloadable as CSV.
- **Heart-rate strap** (optional) — any strap or watch with standard Bluetooth heart rate.
- **Extra sensors appear automatically** when your treadmill reports them: average speed, elevation gain,
  kcal/h, MET, remaining time, power, machine and training status.
- **Easy setup** — Wi-Fi setup hotspot with captive portal, treadmill picker, all settings in the browser,
  firmware updates over Wi-Fi.
- **Safety built in** — STOP always works without a password, the belt stops when the controlling page or
  Home Assistant goes silent, optional "arming" before a remote start, speed and incline limits, and an
  automatic return to the previous firmware after repeated crashes.

## Screenshots

| Graph | Stats & history |
|---|---|
| ![Graph](docs/screenshots/graph.png) | ![Stats](docs/screenshots/stats.png) |

| Settings | Log |
|---|---|
| ![Settings](docs/screenshots/settings.png) | ![Log](docs/screenshots/log.png) |

<p align="center"><img src="docs/screenshots/mobile.png" width="300" alt="Phone view"></p>

## What you need

- An ESP32 board with Bluetooth LE (classic ESP32 DevKit, ESP32-PICO, …), powered by USB.
- A treadmill that speaks FitShow or FTMS over Bluetooth (most treadmills that work with the FitShow app).
- [PlatformIO](https://platformio.org/) to build and flash.
- Optional: Home Assistant with an MQTT broker (e.g. the Mosquitto app).

## Getting started

### 1. Build and flash

```bash
git clone <this repository>
cd TreadmillBridge/firmware
pio run -e esp32dev -t upload      # first time over USB
```

No configuration file is needed: everything is set in the browser.
(If you prefer, copy `include/secrets.example.h` to `include/secrets.h` to pre-fill Wi-Fi, password and MQTT.)

### 2. Connect to Wi-Fi

On first start the bridge opens the open hotspot **`TreadmillBridge-XXXX`**. Join it with your phone; the setup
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
| Control | start, stop, pause buttons; target speed and target incline numbers; arming switches |
| Health | IP address, Wi-Fi signal, uptime, free memory, firmware, restart reason, restart button |

The lifetime counters are `total_increasing` sensors, so Home Assistant can show them per day, week or month in
a statistics graph, or you can add **utility meter** helpers such as "km today" and "km this week".

### 5. FitShow app

Open the FitShow app and connect to **"&lt;treadmill&gt; Bridge"** instead of the treadmill itself.
Everything works as before; Home Assistant can still read along, and adjust speed and incline during an app
workout.

### Updates

After the first USB flash, update over Wi-Fi:

```bash
OTA_PASSWORD='your admin password' pio run -e esp32dev-ota -t upload --upload-port <bridge-ip>
```

or upload `.pio/build/esp32dev/firmware.bin` at `http://<bridge-ip>/update`.

## Settings

All settings live in the browser (**Settings** tab) and are stored on the ESP32:

- **Control** — arming on/off, maximum speed and incline (never above what the treadmill reports itself),
  maximum run time, start speed, auto-stop delay, speed and incline presets.
- **Bluetooth** — name shown in the FitShow app, relay on/off, fixed treadmill address.
- **Heart-rate strap** — on/off and strap picker.
- **Clock** — time zone for the workout history (time comes from your router or `pool.ntp.org`).
- **Home Assistant (MQTT)**, **Wi-Fi** and **web login**.

## Safety

You are controlling a moving belt from a distance. Please:

- Keep the treadmill's **safety key** attached and within reach. The console's stop button and the safety key
  always work, independent of the bridge.
- **STOP** works from the web page (also with space or Esc), Home Assistant and the app, without a password.
- When the belt was started from the bridge, it stops by itself when the controlling page or Home Assistant is
  silent for the auto-stop delay (default 20 s).
- Only start the belt remotely when someone is standing on or next to the treadmill.

## HTTP API

Everything the dashboard does is available as a small JSON API (basic auth `admin`), e.g.
`GET /api/status`, `GET /api/history`, `GET /api/history.csv`, `GET/POST /api/settings`,
`POST /api/control/start|stop|target|arm`. See `firmware/src/network.cpp`.

## Development

```bash
cd firmware
pio run -e esp32dev          # build
pio test -e native           # protocol unit tests on your computer
```

The code is split into small modules in `firmware/src/`: `treadmill` (BLE client), `relay` (BLE server for the
app), `control` (belt control and safety), `mqtt` (Home Assistant), `network` (Wi-Fi, web server, API),
`webui.h` (dashboard), `stats` (counters and history), `hr` (heart-rate strap), `settings` and `health`.
The FitShow and FTMS parsers are in `firmware/lib/`.

## Disclaimer

This is an independent hobby project. It is not affiliated with or endorsed by FitShow or any treadmill
manufacturer. Use it at your own risk.

## License

[MIT](LICENSE)
