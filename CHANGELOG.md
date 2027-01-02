# Changelog

All notable changes to Treadmill Bridge. Versions follow `major.minor.patch`; the bridge offers a new release as an
update when its version is higher than the installed one.

## [0.21.4-beta.5] - 2027-01-02

An early test version. The stable channel does not offer it, and the web installer still installs 0.21.3. Everything from
beta 1 to 4 is in it too.

### Added
- **Incline: your choice** (Settings → Treadmill & safety), for when the bridge gets it wrong. *Automatic*: as the treadmill
  reports it. *Motor*: the treadmill has an incline motor, also when it says it has none. *Set by hand*: for blocks or
  folding legs, with quick buttons; apps, Home Assistant, running power and workout files use your value. *None*: no
  incline buttons, always 0 %. With the last two the bridge never moves an incline motor. Setting it by hand was made by
  @wsekta.
- **Climbed metres** of a workout with incline, on the dashboard, in Home Assistant, in the TCX and FIT files and in the
  messages. Thanks to @wsekta.
- **Your own name for the bridge** on your network, e.g. `http://attic.local` (on the setup page, or Settings → Wi-Fi). Useful
  with more than one bridge. Thanks to @wsekta.

### Changed
- The dashboard no longer shows incline buttons when the treadmill reports that it has no incline.

### Fixed
- **Setup page**: after the first password was set, the new address never appeared. The page now shows the `.local` address
  at once, and the IP address as soon as the bridge is connected. Thanks to @wsekta.

## [0.21.4-beta.4] - 2026-12-31

An early test version, mainly for sports watches and PitPat treadmills. The stable channel does not offer it, and the web
installer still installs 0.21.3.

### Added
- **After a program**: choose what the belt does when a program is finished (Settings → Workout): **pause**, stop or keep
  running. After the pause, *Resume* goes on with the same workout at your "Speed after a program" (default 5 km/h, no
  incline), and *STOP* ends and saves it. After 10 minutes that happens by itself.
- **Reason of the last start** on the Bridge tab and in the treadmill report. After a power dip the page says so, with
  advice about the charger and the cable.
- **Steps of the DeerRun BA16-B** (PitPat treadmills with a 65-byte status). A sports watch on the bridge then gets a
  cadence too. Please tell us whether the number is right.
- **The log shows the connection of a watch or app**: its interval, its time limit and later changes. Their Bluetooth
  addresses are shortened, so these lines can be posted as they are.

### Changed
- **A sports watch stays connected when the treadmill drops out for a moment** (up to 2 minutes). It gets speed 0 until the
  treadmill is back. The bridge used to disconnect it too, so the watch had to look for its sensor again. Apps are still
  disconnected.
- **More radio time for a connected watch**: the bridge announces itself only once a second while something is connected,
  and asks the watch for 6 seconds without contact before the connection is given up. The watch decides whether it agrees.
- **A paired watch gets its speed after every reconnect**, also when it does not ask for it again.
- **Cadence is sent for one leg**, because watches show the double. Treadmills with a step counter could show twice the real
  cadence on a watch.
- **The belt now pauses after a program** instead of stopping, also on bridges that had "Stop after a program" on. Choose
  *Stop* to get the old behaviour back. "Keep running" (the switch was off) stays as it was.
- **The distance stays visible**: after a stop, distance, time, calories and steps stay on the Workout tab and in tablet
  mode as "Last workout", until the next start. Home Assistant keeps them during a pause, also on treadmills that reset
  their own counters.
- STOP during a pause saves the workout at once, instead of after a minute.

### Fixed
- **Start greyed out while a sports watch is connected**: the bridge could take a watch for an app.
- **Log page**: after a restart of the bridge, lines were shown up to 10 times, and sometimes the first lines (with the start
  reason) were missing.
- The web page no longer piles up requests while the bridge restarts.

## [0.21.4-beta.3] - 2026-12-29

A test version. The stable channel does not offer it, and the web installer still installs 0.21.3.

### Added
- **More PitPat treadmills**: models with service `FFFF` and characteristics `FF01`/`FF02` (e.g. BA04 and some BA06-B1) are
  now recognised too.
- The log shows the settings of the Bluetooth connection with the treadmill.

### Changed
- **PitPat treadmills get 6 seconds without contact, instead of 2.5, before the connection is given up.** That can prevent
  short interruptions from ending it. Nothing changes for other treadmills.
- **PitPat treadmills with firmware 37** also send a short status by themselves. The bridge now uses it when the answers to
  its own requests stay away.
- **The serial number of a PitPat treadmill** is shown as `2A 2A 2A …` in the log and in the treadmill report.

## [0.21.4-beta.2] - 2026-12-29

A test version. The stable channel does not offer it, and the web installer still installs 0.21.3.

**From 0.21.3 or 0.21.4-beta.1 you have to upload it by hand once**, through the web interface of your bridge (over Wi-Fi, no
USB cable needed): download the `-ota.bin` for your chip, open the Bridge tab, press *Firmware update* and choose the file.
From this version on the beta channel works, so you can install the next beta with *Check now* → *Install*.

### Added
- **Polish**: the web pages, the Wi-Fi setup page and a README. Thanks to @wsekta.

### Fixed
- **Beta channel on a classic ESP32**: the check stopped with "the answer is too large", because it asked GitHub for three
  releases at once. It now asks for the newest one only, about as much as on the stable channel.

## [0.21.4-beta.1] - 2026-12-29

A test version. The stable channel does not offer it, and the web installer still installs the stable version.

**Install this beta** on a running bridge: download the `-ota.bin` for your chip from the release page and upload it with
the *Firmware update* button on the Bridge tab (`http://<bridge-ip>/update`). Your settings and history stay. Leave the
channel on *stable*: the check of the beta channel does not work on a classic ESP32 in this version. To go back, upload
the `-ota.bin` of 0.21.3 the same way.

### Fixed
- **PitPat treadmills with the FBA1/FBA2 characteristics** (e.g. DeerRun BA16-B, shown as "PitPat-T01") are now
  recognised, instead of connecting and disconnecting over and over. Their 65-byte status is read too. Thanks to
  @maxromanovsky.
- **The treadmill report shows whole notifications** (up to 96 bytes instead of 24).

## [0.21.3] - 2026-12-27

### Fixed
- **Pause is sent once**, like the FitShow app does, so a treadmill with a pause of its own can keep the distance and time
  on its display. The bridge repeated the command while the belt slowed down, and a treadmill can take that as a stop
  and go back to 0. It is only sent again when the treadmill does not react, and a belt that does not slow down after a
  pause still gets a real STOP.

## [0.21.2] - 2026-12-25

### Added
- **Spanish and Portuguese**: the web pages and the Wi-Fi setup page are now also in Spanish, Portuguese for Portugal and
  Portuguese for Brazil. They follow the language of your device, or pick one under Settings → Language & time.
  Corrections are welcome: the texts are in `firmware/web/i18n`.

## [0.21.1] - 2026-12-24

### Added
- **Italian**: the web pages and the Wi-Fi setup page are now also in Italian. They follow the language of your device, or
  pick one under Settings → Language & time. Corrections are welcome: all texts are in `firmware/web/i18n/it.json`.

### Fixed
- The names in the list of programs no longer run under the buttons on some screen sizes, in any language.
- The menu fits better on small phones and narrower computer screens in languages with longer words.

## [0.21.0] - 2026-12-24

### Added
- Treadmills with a FitShow "SW" Bluetooth module (names like `SW5101CAI-2082`, service `FFE0`). They need a registration
  before the start and send their values in a format of their own; their standard FTMS service is empty, so apps get
  FTMS made by the bridge. Made possible by the measurements of [ilsalgo](https://github.com/ilsalgo/TreadmillBridge):
  thank you!
- Footpod for watches: the bridge can be paired without a code and announces the footpod where more watches look for it.
  Some Garmin watches need both.
- Treadmills that go faster than 18 km/h or steeper than 15 %: the limits in the settings now go up to 25 km/h and 40 %.
  Your own settings do not change.

### Changed
- Wi-Fi is ready about 5 to 10 seconds after a start, at the strongest access point right away. Before, the bridge could
  begin at a far one and drop out for a quarter of a minute when it switched.
- When its access point disappears, the bridge moves to another one of the same network after 12 seconds.
- The weekly check for updates is made up for when the bridge was off on Sunday night, once nobody has used it for a few
  minutes. A failed check is no longer repeated every minute.

## [0.20.5] - 2026-12-23

A release with many fixes. Updating is recommended for everyone, and above all for PitPat, DeerRun and Superun treadmills
and for treadmills without standard FTMS.

### Safety
- PitPat, DeerRun and Superun treadmills: for most models the bridge dropped its own commands without sending them, STOP
  included. Start, speed, incline, pause and stop are sent now.
- Every new workout begins at the start speed and flat. Before, the page and Home Assistant kept the speed and incline of
  the last workout for the next start, and some brands first got those before the right ones.
- Apps on a treadmill without its own FTMS: a start that an app sent just before it lost its connection could start the
  belt when an app or watch connected later, and a speed that an app had set while the belt stood still was used when
  someone pressed Start on the console much later. Both are forgotten now.
- On the setup hotspot the password is always asked, also when the web login is switched off. The hotspot is open and
  comes up by itself when Wi-Fi is gone.

### Fixed
- FitShow treadmills without FTMS: a longer workout was saved, and uploaded, as two or more, and at a few combinations of
  speed and incline it was not saved at all.
- A short loss of the Bluetooth connection no longer splits a workout in two; what the treadmill counted meanwhile is added.
- Treadmills with FTMS that send no workout time or distance: the bridge counts these itself, so workouts are saved.
- A second tap on Pause no longer ends the workout, and a workout that was started on the treadmill itself can be paused
  and resumed too.
- Apps on a treadmill without FTMS: a speed directly followed by an incline no longer stops the belt halfway, and a speed
  from the app keeps the incline you set on the treadmill.
- Treadmills with only FTMS and a countdown of more than 4 seconds now go to the start speed, also after a pause.
- A sports watch that uses the footpod no longer blocks Start and programs.
- A heart-rate strap and a foot sensor together: one of the two could stay at "connecting" until a restart. Choosing
  another strap or sensor now works at once.
- Saving a new program never replaces a program with another name (long names and names in other alphabets), and asks first
  when the name is the same.
- Home Assistant: calories for treadmills without FTMS, target speed and incline follow changes made elsewhere, and can be
  changed during a pause.
- The maximum run time no longer counts pauses.
- The clock is set sooner after a start.
- Uploads: a time without internet no longer uses up the tries, so the workout is still uploaded afterwards.

## [0.20.4] - 2026-12-22

### Fixed
- Resume after a pause goes back to the speed and incline you had, also when you had changed them on the treadmill's
  own buttons. Before, the belt could go back to an earlier, higher speed.
- A change on the treadmill's own buttons is followed within a second instead of after 3 to 4 seconds, so a speed or
  incline change on the dashboard right after it no longer brings the old value back.
- When the belt was started on the treadmill or in an app, an incline change right after a speed change (or the other
  way round) no longer stops the belt halfway to its new speed. The same goes for a new Zwift gradient.
- On treadmills with standard FTMS control, a speed or incline that is still changing after a press on the treadmill's
  own buttons is left alone.
- A belt that speeds up very slowly is no longer mistaken for a speed set on the treadmill.
- When a speed change does not reach the bridge, it is sent again together with a next incline change.
- The Wi-Fi repair no longer waits for hours for an app that left without closing its Wi-Fi connection, or for a
  treadmill that stays connected but sends no more data after a workout.

## [0.20.3] - 2026-12-21

### Fixed
- Changing only the speed or only the incline now leaves the other one as the belt really has it, from the dashboard
  and from Home Assistant, also when you changed it on the treadmill's own buttons. Before, a change of the incline in
  Home Assistant could bring back an earlier, higher speed after you had slowed down on the treadmill.
- On a treadmill that does not report its incline, a speed change on the dashboard could set the incline to 0
  (since 0.20.2).
- A speed change right after a program step could undo the new incline of that step.
- The bridge no longer reconnects Wi-Fi, or switches to a stronger access point, while an app is connected over Wi-Fi
  or while someone walks on a belt that was started on the treadmill itself.
- Tablet mode: when the browser refuses to keep the screen on at first, the next tap tries again; and closing tablet
  mode right after opening it no longer keeps the screen on.

### Changed
- `POST /api/control/target` accepts only `speed` or only `incline`: the value that is left out stays as it is.

## [0.20.2] - 2026-12-21

### New
- Tablet mode also asks a phone or tablet to keep its screen on when the bridge's page is opened over plain
  `http://`. It plays a tiny silent video for that, as browsers only allow the usual way on `https://` pages.
- The log shows why the bridge started (power on, update or restart, crash, watchdog, power dip), and the Wi-Fi line
  shows the signal strength, the access point and the channel.
- Wi-Fi repairs itself: when Wi-Fi reports a connection but the MQTT broker has not been reachable for some time,
  the bridge connects to Wi-Fi again. It only does this while it does not run the belt and no app is connected.

### Fixed
- After you changed the incline on the treadmill's own buttons, a speed change on the dashboard or in tablet mode
  set the incline back to the one the bridge had set last. The page now follows the treadmill's incline once it has
  stood still for 5 seconds.
- Saving the settings while the bridge was looking for a treadmill could, rarely, make it restart.

### Security
- A firmware update is only downloaded from a release on GitHub.

### Changed
- The log kept in memory is half its former size, which leaves more memory free. It holds the last 100 or so lines.

## [0.20.1] - 2026-12-18

### Security
- A request that is too large, or whose header is too long, is refused before the bridge reads it, and a large upload
  needs a valid login first. A slow upload no longer holds up the bridge.
- After a wrong password the next try has to wait 1 second, after five wrong ones in a row 10 seconds.
- A return from Strava (or another service) is only accepted when it started with *Connect* on this bridge.
- The admin password is 8 to 64 characters.
- A firmware upload is refused while the bridge controls the belt, an app is connected or a workout runs.
- What an unknown Bluetooth device can make the bridge store in its report is limited.

### Fixed
- A program line with only commas could restart the bridge.
- A long program (close to 600 steps) was sometimes refused for lack of memory.
- Building on Windows or macOS: a firmware file had the same name as a library file there (only upper and lower case
  differed). It is renamed.
- Memory: a finished program, Bluetooth scan results and replies from upload services no longer keep memory in use,
  and uploading a program or a `.zwo` workout makes fewer copies.

## [0.20.0] - 2026-12-18

### New
- **Program chart** on the dashboard and in tablet mode: what you actually ran (speed, incline, heart rate) over the
  plan, with its own incline scale, and your own speed or incline when you change it during a step. Tap the chart to
  zoom in on the next 8 minutes or to see the whole program. In the last 10 seconds of a step it counts down to the
  next one.
- **Simulated treadmill** (Settings → System → Debug): try the page, programs, apps and Home Assistant without a belt.
  A bar at the top has the treadmill's own buttons. It turns itself off when the bridge loses power.
- **Faster and smaller**: the firmware is 188 kB smaller and keeps about 25 kB more memory free during a workout.
  The history and the program list open several times faster, exports up to twice as fast, and reloading the page
  is almost instant.

### Fixed
- The bridge could hang or restart while connecting to or controlling a LifeSpan, Focus, Pafers, Echelon, Eslinker,
  Spirit or Bowflex treadmill, and when starting a Domyos or Sole.
- A program with hundreds of steps could restart the bridge when it was checked or saved. It now works, or says that
  it does not fit.
- A slow or broken connection to the page could hold up the bridge for up to 10 seconds.

## [0.19.2] - 2026-12-16

### New
- **Tablet mode**: quick buttons for your speed presets.
- **Changing speed or incline** shows the new setpoint at once (in blue), and the measured value again after 4 seconds.
  The first tap is sent without delay.
- **After a program** (Settings → Workout): the belt stops, as before, or runs on at a speed you choose.

### Fixed
- **Tablet mode on a phone**: everything fits, and STOP is always in view.
- **Speed and incline** can be changed from the page and Home Assistant when the belt was started on the treadmill
  itself, for example after a program.
- A crash while the bridge was searching for a treadmill that is switched off.
- A crash when a phone with the page open fell behind (locked, weak Wi-Fi).
- A workout is kept in the history when the bridge loses power or restarts halfway.
- STOP at high speed is no longer reported as not confirmed while the belt is still slowing down.

## [0.19.1] - 2026-12-16

### Fixed
- **Checking for updates** crashed and restarted the bridge, because the list of releases on GitHub no longer fits in
  its memory. It now asks only for the newest release. A bridge on an older version may not be able to update by
  itself: download the `-ota.bin` for your chip below and upload it once at `http://<bridge-ip>/update`. Settings and
  history stay.

## [0.19.0] - 2026-12-16

### New
- More treadmills: **Sperax P3 Max** (with incline), **KingSmith** C2 / G1 / G1 Pro / MX16 / X21 / K12 Pro / K9,
  **Merach** walking pads, **RZ_TreadMil**, **LJJ / Abonow** and **GFit** (Cultsport, Fitkit, Voit, RunnerT), and
  **Sole** and other Dyaco consoles (F63, F65, F80, F85, F89, S77, TT8, ST90, Xterra, Fuel), **LifeSpan**,
  **Focus**, **Pafers**, **Wahoo KICKR RUN**, **Technogym MyRun**, **Merach MRK-T**, more **KingSmith** models
  (R2, X21, X23, K12 Pro; their firmware variant is found by itself), and **True** / **Assault** / **WdWay** and
  **Octane Zero Runner** (reading), **Bowflex** T-series start and stop.
- **ProForm / NordicTrack over Wi-Fi**: older iFit Wi-Fi consoles are read and get speed and incline from the
  bridge (Settings → Treadmill & safety: the console's IP address).
- **Foot sensors** (Stryd, Zwift RunPod, Polar Stride, …): cadence, and Stryd's measured power instead of the
  estimate (Settings → Sensors). A foot sensor can also be picked as the treadmill, for treadmills without Bluetooth.
- **PSRAM** is used when the board has it: found by itself at start; large buffers (and on the ESP32-S3 the
  Bluetooth buffers) move there, leaving more of the chip's own RAM for HTTPS uploads. New firmware file and installer
  button for ESP32-S3 boards with 8 MB octal PSRAM (N8R8, N16R8, XIAO ESP32S3). The Bridge tab shows the PSRAM found.
- **Debug** setting (System, off by default): shows the debug tools; the read-only FitShow command moved there.
- The bridge refuses commands that another website sends through your browser (with your saved login).
- Safety logic (auto-stop, "your changes hold" detection, Zwift incline) in its own library with unit tests; fuzz
  tests, sanitizers, static analysis and test coverage run on every push.
- **Zwift hills** (beta, off by default): Zwift sends the route's gradient and the bridge sets the treadmill's
  incline, with a hill strength setting, never above your maximum incline; downhill stays flat; a program on the
  bridge has priority. Settings → Apps & watches.
- **Live push**: the dashboard gets its data over a WebSocket (port 81) instead of asking every second; it falls
  back to polling by itself.
- **Incline strength** for programs: scales every program's incline (e.g. 50 % for steep GPX routes); the program
  chart shows the scaled incline.
- **Your changes hold** (optional, off by default): a speed or incline change of your own during a program (on the
  treadmill, the page, Home Assistant or an app) stays until the next step; the program box shows it.
- **Search in the settings**: type a word and only the matching settings stay, in every language of the page.
- **For Garmin**: download a program as a Garmin workout (`.fit`): repeats stay repeats, speed or heart-rate
  targets, incline in the step names. Copy it to the watch's `GARMIN/NewFiles` folder.

### Changed
- Strava: the setup text now says that Strava requires a paid Strava subscription to create your own API
  application (since June 2026); intervals.icu and Runalyze work with a free account.
- Choosing the treadmill automatically: the bridge now looks for 2.5 s and takes the treadmill it was connected
  to before, otherwise the one with the strongest signal, instead of the first one it sees. Exercise bikes,
  rowers and cross trainers that advertise the fitness-machine service are no longer taken for a treadmill.
- A device that fails to connect, or offers nothing the bridge can use, is skipped for a while so another
  treadmill nearby gets its turn; retries wait longer after repeated failures (up to 30 s).
- A device that offers the FitShow service but never answers is let go after 20 s (automatic choice only).
- Treadmills the bridge can only read (True, a foot sensor used as the treadmill) now refuse Start at once
  instead of waiting for a belt that never starts.
- Settings page: a wrong value is shown at its field with the allowed range before saving; changed fields get a
  dot and their section is marked in the menu. The heart-rate strap and foot sensor search now list devices as they
  turn up, like the treadmill search, and say when the setting must be turned on and saved first.
- Error texts say "an app" instead of "the FitShow app": any app connected to the bridge counts.
  The Home Assistant sensor "FitShow app connected" is now called "App connected"; its entity ID stays the same.
- The dashboard says what STOP does on your treadmill: it stops the belt, it waits for the treadmill's paddle (Wahoo
  KICKR RUN), or the treadmill can only be stopped on its own console. Before, it said that STOP always works.

## [0.18.0] - 2026-12-14

### New
- **Programs**, run by the bridge itself: steps by time or distance, ramps, repeats and heart-rate steps, in a
  simple text format with a live preview; import Zwift workouts (`.zwo`), GPX routes (hills become incline steps) and
  XML `<row>` lists. Twelve example programs. New Programs tab, Home Assistant "Program" sensor.
- **Heart-rate mode**: the speed follows a target heart rate, with a maximum speed.
- **Program on the dashboard**: the whole profile (speed, incline, heart-rate zones) with where you are, the next
  three steps and the time left; the same strip in tablet mode; a mini profile per program in the list.
- **Zwift over Wi-Fi** (DIRCON, optional): the bridge's FTMS treadmill on the network.
- **Running power** estimate (speed, incline, body weight) for apps, Home Assistant and the dashboard.
- **More treadmills**: PitPat (DeerRun, Superun), Sperax RM-01/RM-02, Domyos, Spirit XT385/XT485/XT800/XT900, Echelon
  Stride, Eslinker, Ypoo (read and control) and Nautilus/Schwinn/Bowflex (read), all translated to FTMS for apps.
- **Workout chart**: open any workout in the history as a chart (speed, incline, heart rate) with a summary and
  splits per km.
- **Delete a workout** from the history, together with its track and export files. The lifetime totals stay as they
  are, so Home Assistant statistics never go backwards.
- **Uploads**: Strava, intervals.icu, Runalyze, SportTracks, Smashrun and a webhook; **notifications** via ntfy,
  Pushover or Telegram. Upload status per workout in the history.
- **FIT export** next to TCX.
- **Optional web login** (Settings → Web login).

### Changed
- New look: settings grouped under Treadmill, Connections, Uploads & sharing and System; upload services fold open
  with their status; one restart note per section; time zone under Language & time.
- On phones: tab icons, the Tablet button in the header, a floating STOP button when the real one is scrolled away,
  and the settings menu as a row of chips.

## [0.17.0] - 2026-12-11

### New
- **Pause and resume.** Pause stops the belt and keeps the workout; **Resume** starts it again at the speed and
  incline from before the pause, and time, distance and calories continue. Resume is on the workout page (the Pause
  button turns into Resume), in tablet mode (next to STOP) and in Home Assistant (new Resume button), with the same
  arming rule as Start. STOP still ends the workout. A pause of more than 30 minutes becomes a stop.
- Works on treadmills with a pause of their own and on treadmills without one (they stop and reset their
  counters on pause; the bridge keeps adding up, so the workout stays one workout in the history and the export).
- A treadmill paused at its console can be resumed or stopped from the bridge.

### Fixed
- Pause sends the same command as the FitShow app (`53 0A`); FTMS apps that pause through the bridge get it too.
- A pause longer than a minute no longer splits the workout in two in the history.
- If the treadmill does not take the pause command and keeps running, the bridge sends a real STOP.

### Changed
- The Tablet button in the menu has more space and a divider before it, so it is not pressed by accident.

## [0.16.0] - 2026-12-08

### New
- **Treadmill report** (Bridge tab): one click collects what the bridge sees over Bluetooth (nearby devices, the
  treadmill's services, last data) without IP addresses or Wi-Fi names, and opens a GitHub issue with it.
  **Look inside a device…** connects to an unknown treadmill for a few seconds, lists its services and records what
  it sends, without ever writing to it.
- **Dutch and German**: the web pages follow the language of your device, or pick one under Settings → Language.
  Translations are one file per language (`firmware/web/i18n`).

### Changed
- **Auto-stop can be switched off**, and is off on new bridges: the belt no longer stops when the page or Home
  Assistant that started it goes silent, unless you turn it on (Settings → Treadmill & safety). Bridges set up
  before this version keep it on until you change it. STOP, the limits and the safety key work as before.
- **Find treadmill** shows that it is searching (spinner and countdown), lists treadmills as they turn up, strongest
  first, and explains what to do when none is found.

## [0.15.1] - 2026-12-08

### Changed
- **Settings page redesigned**: one clean list with a section menu, a short explanation under every setting, units
  in the fields, sub-settings indented under the switch they belong to, and a save bar that only appears when
  something changed.
- **Tablet mode**: incline buttons next to the incline value (on phones in their own row); hidden when the
  treadmill has no incline.
- The dashboard shows the last known values right away instead of an empty page, and switching tabs no longer
  fills the browser's back history.
- **Adjust totals** only changes the totals you fill in (the current values are shown in grey); total time
  accepts decimals. Before, saving with an empty field could reset that total or round the time to whole hours.

## [0.15.0] - 2026-12-08

### New
- **Web installer**: install the firmware from the browser (Chrome or Edge) at
  <https://wouterjn.github.io/TreadmillBridge/>, no tools needed.
- **Wi-Fi over USB**: right after installing, the web installer asks for your Wi-Fi network and sends it to the
  bridge over the USB cable (Improv Wi-Fi), then opens the setup page. The setup hotspot still works as before.
- **Footpod for sports watches**: the bridge can also act as a Bluetooth running footpod (Running Speed and
  Cadence), so Garmin, Polar, Coros and Suunto watches record the treadmill's exact speed, distance and cadence.
  Off by default (Settings → Apps & watches).
- **WalkingPad support**: KingSmith WalkingPads with their own protocol (A1, R1, P1, C1 and similar) work like any
  other treadmill: dashboard, statistics, Home Assistant, control and FTMS for apps.
- **ESP32-S3 and ESP32-C3**: release files for these chips too; the web installer picks the right one, and each
  bridge only installs updates for its own chip.
- **Settings page regrouped** into Treadmill & safety, Workout, Apps & watches, Heart-rate strap and Network,
  with switches, short help texts ("more…" for details), fields that only show when they apply, a time zone
  picker instead of a POSIX rule, and a bar that counts unsaved changes. Settings that need a restart are marked ↻.
  Update check, release channel, backup and restore moved to the Bridge tab.
- **Tablet mode**: a full-screen view with huge numbers, a big STOP button and speed buttons (Tablet in the
  menu, or open the dashboard with `#tablet`).
- **Beta channel**: under Bridge → Firmware you can choose to also get pre-releases (e.g.
  0.16.0-beta.1) before everyone else.

### Changed
- **Arming is off by default**: Start works directly on a new bridge (an existing bridge keeps its setting).
  The other safety features (STOP always allowed, auto-stop when the page or Home Assistant goes silent, speed and
  incline limits) stay as they are.
- **Home Assistant**: "Control armed" and "Control armed time left" only appear while "Arming required" is on.
- **Faster dashboard**: the web pages are sent compressed (about 14 kB instead of 45 kB), which also frees
  33 kB of flash.
- The update check retries once after a network error.

### Project
- Releases are now built and published automatically by GitHub Actions; every change is built and tested.
- Exact versions of the platform and libraries, so the same source always gives the same firmware; Dependabot
  keeps the GitHub Actions up to date.
- More unit tests: backup/settings JSON, version comparison (including pre-releases), release selection and TCX
  output.
- The web pages are now normal files in `firmware/web/`.
- Changelog and issue templates (bug report, treadmill report, feature request).

## [0.14.0] - 2026-12-08

### New
- **Maintenance reminder**: e.g. "lubricate the belt" every 300 km or 90 days (adjustable, 0 = off). Shown on the
  Stats tab and in Home Assistant (distance and days left, "maintenance due", "Maintenance done" button).
- **TCX export**: the last 30 workouts can be downloaded as a TCX file (time, distance, speed, heart rate) from the
  workout history, for Strava, Garmin Connect and others.
- **Heart rate to apps** (optional, off by default): passes the heart rate of your strap on to FTMS and FitShow
  apps, and offers it as a standard heart-rate service.
- **Updates from GitHub**: the bridge checks for a new release weekly (Sunday night, can be turned off) or on
  demand, and installs it with one click from the Bridge tab or the Home Assistant update entity.
- **Backup and restore**: download all settings (optionally with the lifetime counters) as one file and restore
  them on the same or a new bridge.

## [0.13.0] - 2026-12-07

First public release.

- **FTMS for every app**: the bridge appears as a standard FTMS treadmill for Zwift, Kinomap, QZ and other apps.
  Treadmills that only speak FitShow get FTMS translated from FitShow.
- **FitShow app** keeps working through the bridge.
- **Home Assistant** via MQTT auto-discovery: live data, faults, control, lifetime counters and health info.
- **Web dashboard** with live workout view, graph, stats, workout history (CSV), log and settings.
- **Optional heart-rate strap**, **Wi-Fi setup hotspot**, **updates over Wi-Fi**, **automatic rollback** after
  repeated crashes.

[0.15.0]: https://github.com/WouterJN/TreadmillBridge/releases/tag/v0.15.0
[0.14.0]: https://github.com/WouterJN/TreadmillBridge/releases/tag/v0.14.0
[0.13.0]: https://github.com/WouterJN/TreadmillBridge/releases/tag/v0.13.0
