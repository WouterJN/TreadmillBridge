#pragma once
// Single-page dashboard served at "/" (tabs: Workout, Graph, Log, Bridge, Settings).
// Everything is fetched from /api/* (see network.cpp).
#include <pgmspace.h>

static const char kIndexHtml[] PROGMEM = R"WEBUI(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#0f1216">
<title>Treadmill Bridge</title>
<style>
:root{--bg:#0f1216;--card:#181c22;--card2:#1f242c;--line:#2a313b;--txt:#e7ebf0;--mut:#8a94a3;
--acc:#4cc2ff;--ok:#3ccf7e;--warn:#f5b942;--bad:#ff5a5f;--r:14px;--hdr:52px;--tab:0px}
*{box-sizing:border-box}html,body{margin:0;height:100%;background:var(--bg);color:var(--txt);
font:15px/1.4 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;overflow:hidden}
header{height:var(--hdr);display:flex;align-items:center;gap:14px;padding:0 14px;border-bottom:1px solid var(--line);background:#12161b}
header h1{font-size:16px;margin:0;font-weight:650;white-space:nowrap}
header h1 small{color:var(--mut);font-weight:400;margin-left:4px}
nav{display:flex;gap:2px;margin-left:8px;min-width:0;overflow-x:auto;scrollbar-width:none}nav button{white-space:nowrap}
nav button{background:none;border:0;border-radius:8px;color:var(--mut);padding:7px 12px;font-weight:550}
nav button.act{background:var(--card2);color:var(--txt)}
.pills{display:flex;gap:6px;margin-left:auto}
.pill{display:flex;align-items:center;gap:6px;border:1px solid var(--line);border-radius:99px;padding:2px 9px;font-size:12px;color:var(--mut);white-space:nowrap}
.dot{width:8px;height:8px;border-radius:50%;background:var(--mut)}
.on .dot{background:var(--ok)}.on{color:var(--txt)}.warn .dot{background:var(--warn)}.off .dot{background:var(--bad)}
.page{display:none;height:calc(100vh - var(--hdr) - var(--tab));height:calc(100dvh - var(--hdr) - var(--tab));padding:14px;overflow:auto}
.page.act{display:grid;gap:14px}
.card{background:var(--card);border:1px solid var(--line);border-radius:var(--r);padding:14px;min-width:0;min-height:0}
.card h2{font-size:12px;text-transform:uppercase;letter-spacing:.08em;color:var(--mut);margin:0 0 10px;font-weight:600;display:flex;gap:8px;align-items:center}
.card h2 .sp{margin-left:auto;text-transform:none;letter-spacing:0;font-weight:400}
/* Workout */
#p-workout{grid-template-columns:minmax(0,1.35fr) minmax(300px,1fr);grid-template-rows:minmax(0,1fr)}
.live{display:flex;flex-direction:column}
.hero{display:flex;align-items:center;gap:16px;flex:1 1 auto;min-height:0}
.big{font-size:clamp(56px,12vh,120px);font-weight:750;line-height:1;font-variant-numeric:tabular-nums;letter-spacing:-2px;white-space:nowrap}
.big small{font-size:.22em;color:var(--mut);font-weight:500;letter-spacing:0;margin-left:6px}
.hero .side{display:flex;flex-direction:column;gap:8px;align-items:flex-start}
.state{font-size:14px;padding:3px 10px;border-radius:8px;background:var(--card2);border:1px solid var(--line)}
.state.run{color:var(--ok);border-color:#2b5c43}.state.stop{color:var(--warn)}
.spark{width:100%;height:clamp(50px,12vh,110px);display:block;margin:6px 0 10px}
.tiles{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:10px}
.tile{background:var(--card2);border:1px solid var(--line);border-radius:10px;padding:8px 10px;min-width:0}
.tile .l{font-size:12px;color:var(--mut);white-space:nowrap}
.tile .v{font-size:clamp(18px,3.2vh,28px);font-weight:650;font-variant-numeric:tabular-nums;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.tile .v small{font-size:.5em;color:var(--mut);font-weight:400;margin-left:3px}
.src{font-size:12px;color:var(--mut);margin-top:8px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.ctl{display:flex;flex-direction:column;gap:10px;overflow:auto}
button{font:inherit;color:var(--txt);background:var(--card2);border:1px solid var(--line);border-radius:10px;padding:9px 12px;cursor:pointer;touch-action:manipulation}
button:hover{border-color:#3a4452}button:active{transform:scale(.97)}button:disabled{opacity:.4;cursor:not-allowed}
.stop{width:100%;background:var(--bad);border-color:var(--bad);color:#fff;font-size:24px;font-weight:800;padding:14px;letter-spacing:.12em}
.row{display:flex;gap:8px}.row>*{flex:1}
.prim{background:var(--ok);border-color:var(--ok);color:#06140c;font-weight:700}
.armed{background:#3a2f12!important;border-color:var(--warn)!important;color:var(--warn)!important}
.adj{display:grid;grid-template-columns:auto auto 1fr auto auto;gap:6px;align-items:center}
.adj .val{text-align:center;font-size:26px;font-weight:700;font-variant-numeric:tabular-nums;white-space:nowrap}
.adj .val small{font-size:13px;color:var(--mut);font-weight:400}
.adj button{min-width:48px;font-size:17px;font-weight:600;padding:8px}
.lbl{font-size:12px;color:var(--mut);margin-bottom:-4px}
.chips{display:flex;gap:6px;flex-wrap:wrap}.chips button{padding:5px 10px;font-size:13px;border-radius:99px}
.chips button.sel{border-color:var(--acc);color:var(--acc)}
.note{font-size:12px;color:var(--mut)}
.banner{display:none;padding:8px 10px;border-radius:8px;font-size:13px}
.banner.show{display:block}.banner.err{background:#3a1517;color:#ffb3b5}.banner.info{background:#13283a;color:#a9dcff}.banner.okb{background:#123323;color:#a6f0c6}
/* Graph */
#p-graph{grid-template-rows:auto minmax(0,1fr)}
#chart{width:100%;height:100%;display:block}
.seg button{padding:5px 10px;font-size:13px}.seg button.act{border-color:var(--acc);color:var(--acc)}
/* Log */
#p-log{grid-template-rows:minmax(0,1fr)}
#p-log .card{display:flex;flex-direction:column}
#log{flex:1;min-height:0;background:#0b0d10;border:1px solid var(--line);border-radius:10px;overflow:auto;
font:12px/1.45 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;padding:8px 10px;white-space:pre-wrap;margin:0}
#log .e{color:var(--bad)}#log .c{color:var(--warn)}#log .a{color:var(--acc)}#log .m{color:#c59bff}
/* Bridge + Settings */
#p-bridge,#p-settings,#p-stats{grid-template-columns:repeat(auto-fit,minmax(min(100%,340px),1fr));grid-auto-rows:max-content;align-content:start;align-items:start}
#p-bridge .card,#p-settings .card,#p-stats .card{min-height:auto}
.kv{display:grid;grid-template-columns:auto 1fr;gap:6px 14px;font-size:13.5px}
.kv div:nth-child(odd){color:var(--mut)}.kv div{overflow-wrap:anywhere}
pre.sv{font:12px/1.4 ui-monospace,Menlo,Consolas,monospace;background:#0b0d10;border:1px solid var(--line);border-radius:10px;padding:8px;max-height:45vh;overflow:auto;white-space:pre-wrap;margin:0}
input,select{font:inherit;background:var(--card2);color:var(--txt);border:1px solid var(--line);border-radius:8px;padding:7px 9px;width:100%}
input[type=checkbox]{width:auto}
.f{display:grid;grid-template-columns:minmax(110px,150px) minmax(0,1fr);gap:8px 12px;align-items:center;font-size:13.5px}
.f label{color:var(--mut)}.f .h{grid-column:2;font-size:12px;color:var(--mut);margin-top:-4px}
.actions{position:sticky;bottom:0;grid-column:1/-1;display:flex;gap:8px;align-items:center;background:var(--bg);padding-top:4px}
.actions .banner{flex:1}
a{color:var(--acc);text-decoration:none}
.toast{position:fixed;left:50%;bottom:calc(var(--tab) + 18px);transform:translateX(-50%);background:var(--card2);border:1px solid var(--line);
padding:10px 16px;border-radius:10px;opacity:0;transition:.25s;pointer-events:none;z-index:9}
.toast.show{opacity:1}
/* phone / small tablet */
@media(max-width:820px){:root{--tab:58px}
 nav{position:fixed;left:0;right:0;bottom:0;height:var(--tab);margin:0;background:#12161b;border-top:1px solid var(--line);justify-content:space-around;z-index:8;padding-bottom:env(safe-area-inset-bottom)}
 nav button{flex:1;font-size:12.5px;padding:4px}
 .pills .pill span.t{display:none}.pill{padding:4px 6px}
 #p-workout{grid-template-columns:1fr;grid-template-rows:auto auto}
 .tiles{grid-template-columns:repeat(4,minmax(0,1fr));gap:6px}.tile{padding:6px 8px}
 .f{grid-template-columns:1fr}.f .h{grid-column:1}
 html,body{overflow:auto}.page{height:auto;min-height:calc(100dvh - var(--hdr) - var(--tab));padding-bottom:calc(var(--tab) + 14px)}
}
@media(max-width:480px){.tiles{grid-template-columns:repeat(2,minmax(0,1fr))}}
table.hist{width:100%;border-collapse:collapse;font-size:13px}table.hist th,table.hist td{padding:4px 6px;text-align:right;border-bottom:1px solid #8883;white-space:nowrap}table.hist th:first-child,table.hist td:first-child{text-align:left}
</style></head><body>
<header>
 <h1>Treadmill Bridge <small id="ver"></small></h1>
 <nav id="nav">
  <button data-p="workout" class="act">Workout</button><button data-p="graph">Graph</button><button data-p="stats">Stats</button>
  <button data-p="log">Log</button><button data-p="bridge">Bridge</button><button data-p="settings">Settings</button>
 </nav>
 <div class="pills">
  <span class="pill" id="p-tm" title="Treadmill"><span class="dot"></span><span class="t">Treadmill</span></span>
  <span class="pill" id="p-app" title="FitShow app"><span class="dot"></span><span class="t">App</span></span>
  <span class="pill" id="p-mqtt" title="Home Assistant"><span class="dot"></span><span class="t">HA</span></span>
  <span class="pill" id="p-wifi" title="Wi-Fi"><span class="dot"></span><span class="t" id="wifit">Wi-Fi</span></span>
 </div>
</header>

<section class="page act" id="p-workout">
 <div class="card live">
  <h2>Live <span class="sp" id="tmname"></span></h2>
  <div class="hero">
   <div class="big" id="speed">0.0<small>km/h</small></div>
   <div class="side"><div class="state" id="state">–</div><div class="note" id="phase">idle</div></div>
  </div>
  <canvas class="spark" id="spark"></canvas>
  <div class="tiles">
   <div class="tile"><div class="l">Incline</div><div class="v" id="t-inc">0<small>%</small></div></div>
   <div class="tile"><div class="l">Distance</div><div class="v" id="t-dist">0.00<small>km</small></div></div>
   <div class="tile"><div class="l">Time</div><div class="v" id="t-time">0:00</div></div>
   <div class="tile"><div class="l">Pace</div><div class="v" id="t-pace">–<small>/km</small></div></div>
   <div class="tile"><div class="l">Calories</div><div class="v" id="t-kcal">0<small>kcal</small></div></div>
   <div class="tile"><div class="l">Heart rate</div><div class="v" id="t-hr">–<small>bpm</small></div></div>
   <div class="tile"><div class="l">Steps</div><div class="v" id="t-steps">0</div></div>
   <div class="tile"><div class="l">Avg speed</div><div class="v" id="t-avg">–<small>km/h</small></div></div>
  </div>
  <div class="tiles" id="xtiles" style="margin-top:10px"></div>
  <div class="banner" id="prob"></div>
  <div class="src" id="src"></div>
 </div>
 <div class="card ctl">
  <button class="stop" id="b-stop">STOP</button>
  <div class="row"><button id="b-pause">Pause</button><button id="b-arm">Arm</button><button class="prim" id="b-start">Start</button></div>
  <div class="lbl">Speed</div>
  <div class="adj"><button data-sp="-1">−1</button><button data-sp="-0.1">−.1</button>
   <div class="val" id="tsp">2.0<small> km/h</small></div><button data-sp="0.1">+.1</button><button data-sp="1">+1</button></div>
  <div class="chips" id="spchips"></div>
  <div class="lbl">Incline</div>
  <div class="adj"><button data-in="-5">−5</button><button data-in="-1">−1</button>
   <div class="val" id="tin">0<small> %</small></div><button data-in="1">+1</button><button data-in="5">+5</button></div>
  <div class="chips" id="inchips"></div>
  <div class="banner" id="msg"></div>
  <div class="note"><span id="armhint">Arm → </span>set speed → Start. Keys: <b>space/Esc</b> STOP, <b>↑↓</b> speed, <b>←→</b> incline.
   Belt stops if this page or HA is silent for <span id="hbs">20</span> s. Keep the safety key attached.</div>
 </div>
</section>

<section class="page" id="p-graph">
 <div class="row seg" style="flex:0" id="range">
  <button data-m="5">5 min</button><button data-m="15" class="act">15 min</button><button data-m="30">30 min</button><button data-m="60">60 min</button>
  <span class="note" style="align-self:center;flex:3;text-align:right"><span style="color:var(--acc)">■</span> speed (km/h) &nbsp;<span style="color:var(--warn)">■</span> incline (%) &nbsp;<span style="color:var(--bad)">■</span> heart rate</span>
 </div>
 <div class="card" style="padding:8px"><canvas id="chart"></canvas></div>
</section>

<section class="page" id="p-stats">
 <div class="card"><h2>All time <span class="sp" id="st-since"></span></h2>
  <div class="tiles" style="grid-template-columns:repeat(auto-fit,minmax(130px,1fr))">
   <div class="tile"><div class="l">Distance</div><div class="v" id="st-km">–<small>km</small></div></div>
   <div class="tile"><div class="l">Time</div><div class="v" id="st-time">–</div></div>
   <div class="tile"><div class="l">Calories</div><div class="v" id="st-kcal">–<small>kcal</small></div></div>
   <div class="tile"><div class="l">Steps</div><div class="v" id="st-steps">–</div></div>
   <div class="tile"><div class="l">Workouts</div><div class="v" id="st-wo">–</div></div>
  </div>
  <p class="note">Counted by the bridge for every workout (bridge, Home Assistant, FitShow app or console) and kept in its flash.
  Home Assistant makes day / week / month totals from these sensors.</p></div>
 <div class="card"><h2>Current workout</h2><div class="kv" id="st-cur"></div></div>
 <div class="card"><h2>Last workout</h2><div class="kv" id="st-last"></div></div>
 <div class="card" style="grid-column:1/-1"><h2>History <span class="sp"><a href="/api/history.csv">download CSV</a></span></h2>
  <p class="note" style="margin-top:0">TCX files (time, distance, speed, heart rate) can be uploaded to Strava, Garmin Connect and others as a manual activity.</p>
  <div style="overflow-x:auto"><table class="hist" id="st-hist"></table></div></div>
 <div class="card"><h2>Maintenance</h2><div class="kv" id="st-maint"></div>
  <div class="row" style="margin-top:10px"><button id="b-maint">Done: start a new interval</button></div>
  <p class="note">E.g. lubricate the belt. Interval in Settings → Maintenance. Home Assistant gets "Maintenance due" and a "Maintenance done" button.</p>
  <div class="banner" id="mtmsg"></div></div>
 <div class="card"><h2>Adjust totals</h2>
  <p class="note">E.g. take over the total distance from the treadmill console. Workouts and steps are kept.</p>
  <div class="f"><label for="sx-km">Total distance (km)</label><input id="sx-km" type="number" step="0.1" min="0">
  <label for="sx-kcal">Total calories</label><input id="sx-kcal" type="number" step="1" min="0">
  <label for="sx-h">Total time (hours)</label><input id="sx-h" type="number" step="1" min="0"></div>
  <div class="row" style="margin-top:10px"><button id="b-stset">Set totals</button><button id="b-streset">Reset everything to 0</button></div>
  <div class="banner" id="stmsg"></div></div>
</section>

<section class="page" id="p-log">
 <div class="card">
  <h2>Log <span class="sp" style="display:flex;gap:8px;align-items:center"><input type="text" id="flt" placeholder="filter" style="width:160px">
   <label style="white-space:nowrap"><input type="checkbox" id="follow" checked> follow</label></span></h2>
  <pre id="log"></pre>
 </div>
</section>

<section class="page" id="p-bridge">
 <div class="card"><h2>Status</h2><div class="kv" id="sys"></div>
  <div class="row" style="margin-top:12px"><button id="b-restart">Restart bridge</button><button onclick="location.href='/update'">Firmware update</button></div></div>
 <div class="card"><h2>Firmware</h2><div class="kv" id="upd"></div>
  <div class="row" style="margin-top:12px"><button id="b-updchk">Check now</button><button class="prim" id="b-updinst" style="display:none">Install</button></div>
  <p class="note">Checking and installing restart the bridge into a short update mode without Bluetooth (about 30 s for a check, 1–2 min for an install). Only while the belt is idle and no app is connected.
  A file can still be uploaded by hand at <a href="/update">/update</a>.</p><div class="banner" id="updmsg"></div></div>
 <div class="card"><h2>Treadmill Bluetooth services</h2><pre class="sv" id="svc">loading…</pre></div>
 <div class="card"><h2>Read-only FitShow command</h2>
  <div class="row"><input type="text" id="hex" placeholder="e.g. 50 02" style="flex:2"><button id="b-send">Send</button></div>
  <p class="note">Only 50/51/52 (info/status/data) are allowed. The reply appears in the Log tab.
  Raw data: <a href="/api/status" target="_blank">status JSON</a> · <a href="/log" target="_blank">full log</a></p></div>
</section>

<section class="page" id="p-settings">
 <div class="card"><h2>Control</h2><div class="f">
  <label for="s-require_arm">Arming required</label><select id="s-require_arm"><option value="1">yes: Arm before Start</option><option value="0">no: Start works directly</option></select>
  <div class="h">Same setting as the "Arming required" switch in Home Assistant.</div>
  <label for="s-max_speed">Max speed (km/h)</label><input id="s-max_speed" type="number" step="0.1" min="1" max="18">
  <label for="s-max_incline">Max incline</label><input id="s-max_incline" type="number" step="1" min="0" max="15">
  <label for="s-max_run_min">Max run time (min)</label><input id="s-max_run_min" type="number" step="1" min="0" max="600"><div class="h">0 = no limit</div>
  <label for="s-start_speed">Start speed (km/h)</label><input id="s-start_speed" type="number" step="0.1" min="1" max="18">
  <label for="s-heartbeat_s">Auto-stop after (s)</label><input id="s-heartbeat_s" type="number" step="1" min="5" max="120">
  <div class="h">Belt stops when the controlling page or Home Assistant is silent this long (5–120 s).</div>
  <label for="s-speed_presets">Speed presets</label><input id="s-speed_presets" type="text">
  <label for="s-incline_presets">Incline presets</label><input id="s-incline_presets" type="text"><div class="h">Comma-separated, e.g. 0,2,4,6</div>
 </div></div>
 <div class="card"><h2>Bluetooth</h2><div class="f">
  <label for="s-bridge_name">Name in apps</label><input id="s-bridge_name" type="text" maxlength="29">
  <label for="s-relay_enabled">App relay</label><select id="s-relay_enabled"><option value="1">on</option><option value="0">off</option></select>
  <label for="s-ftms_mode">FTMS for apps</label><select id="s-ftms_mode"><option value="auto">auto</option><option value="translate">always translate from FitShow</option></select>
  <div class="h">For Zwift, Kinomap, QZ and other FTMS apps. Auto: the treadmill's own FTMS, or translated from FitShow if it has none. "Always translate" helps when a treadmill's own FTMS is limited.</div>
  <label for="s-treadmill_address">Treadmill address</label><input id="s-treadmill_address" type="text" placeholder="empty = first FitShow/FTMS treadmill">
  <label></label><div><button id="b-findtm" type="button">Show treadmills found</button><div id="tmlist" class="chips" style="margin-top:6px"></div></div>
  <div class="h">Changes here need a restart.</div>
 </div></div>
 <div class="card"><h2>Heart-rate strap</h2><div class="f">
  <label for="s-hr_enabled">Heart-rate strap</label><select id="s-hr_enabled"><option value="0">off</option><option value="1">on</option></select>
  <label for="s-hr_address">Strap address</label><input id="s-hr_address" type="text" placeholder="aa:bb:cc:dd:ee:ff">
  <label></label><div><button id="b-findhr" type="button">Search straps (10 s)</button><div id="hrlist" class="chips" style="margin-top:6px"></div></div>
  <div class="h">Any strap or watch that sends standard Bluetooth heart rate (wear it / start "broadcast heart rate"). Its heart rate replaces the treadmill's in Home Assistant and on this page. Turn on, save, then search.</div>
  <label for="s-hr_to_apps">Heart rate to apps</label><select id="s-hr_to_apps"><option value="0">off</option><option value="1">on</option></select>
  <div class="h">Also send the strap's heart rate to the apps connected to the bridge (FitShow, FTMS apps), and offer it as a Bluetooth heart-rate sensor (e.g. for Zwift). Needs a restart.</div>
 </div></div>
 <div class="card"><h2>Clock</h2><div class="f">
  <label for="s-timezone">Time zone (POSIX)</label><input id="s-timezone" type="text">
  <div class="h">For the dates in the workout history. Netherlands: CET-1CEST,M3.5.0,M10.5.0/3. Time comes from the router / pool.ntp.org.</div>
 </div></div>
 <div class="card"><h2>Maintenance</h2><div class="f">
  <label for="s-maint_km">Every (km)</label><input id="s-maint_km" type="number" step="1" min="0" max="5000">
  <label for="s-maint_days">Or every (days)</label><input id="s-maint_days" type="number" step="1" min="0" max="730">
  <div class="h">Reminder for e.g. lubricating the belt, whichever comes first. 0 = off. Check your treadmill's manual; often every 300 km or 3 months.</div>
 </div></div>
 <div class="card"><h2>Updates and backup</h2><div class="f">
  <label for="s-update_check">Check for updates</label><select id="s-update_check"><option value="1">weekly</option><option value="0">off</option></select>
  <div class="h">Looks for a newer release on GitHub on Sunday night (the bridge restarts for about 30 s, only when idle). Installing always needs a click (Bridge tab) or Home Assistant.</div>
  <label>Backup</label><div><a href="/api/backup"><button type="button">Download backup</button></a></div>
  <div class="h">Settings (including the Wi-Fi and MQTT passwords, not the admin password) and the counters. Keep the file safe.</div>
  <label for="rs-file">Restore</label><input id="rs-file" type="file" accept=".json,application/json">
  <label></label><label style="color:var(--txt)"><input type="checkbox" id="rs-cnt" checked> also restore the counters (km, kcal, time, workouts)</label>
  <label></label><div><button type="button" id="b-restore">Restore from file</button></div>
 </div><div class="banner" id="bkmsg" style="margin-top:8px"></div></div>
 <div class="card"><h2>Home Assistant (MQTT)</h2><div class="f">
  <label for="s-mqtt_host">Broker</label><input id="s-mqtt_host" type="text" placeholder="empty = off">
  <label for="s-mqtt_port">Port</label><input id="s-mqtt_port" type="number" min="1" max="65535">
  <label for="s-mqtt_user">User</label><input id="s-mqtt_user" type="text">
  <label for="s-mqtt_password">Password</label><input id="s-mqtt_password" type="password" placeholder="unchanged" autocomplete="new-password">
  <div class="h">Changes here need a restart.</div>
 </div></div>
 <div class="card"><h2>Wi-Fi</h2><div class="f">
  <label for="s-wifi_ssid">Network</label><input id="s-wifi_ssid" type="text" placeholder="empty = network stored in the ESP32">
  <label for="s-wifi_password">Password</label><input id="s-wifi_password" type="password" placeholder="unchanged" autocomplete="new-password">
  <div class="h">Changes need a restart. Easier: <a href="/setup">Wi-Fi setup page</a> (searches networks). If the bridge cannot connect
  for 45 s it opens the hotspot "TreadmillBridge-XXXX" with this setup page.</div>
 </div></div>
 <div class="card"><h2>Web login</h2><div class="f">
  <label>User</label><div>admin</div>
  <label for="s-admin_password">New password</label><input id="s-admin_password" type="password" placeholder="unchanged" autocomplete="new-password">
  <label for="s-admin_password2">Repeat</label><input id="s-admin_password2" type="password" placeholder="unchanged" autocomplete="new-password">
  <div class="h">At least 8 characters. Also used for Wi-Fi firmware updates (after a restart). Your browser will ask to log in again.</div>
 </div></div>
 <div class="actions"><button class="prim" id="b-save" style="flex:0 0 auto">Save</button>
  <button id="b-reload" style="flex:0 0 auto">Undo changes</button><button id="b-defaults" style="flex:0 0 auto">Defaults</button>
  <div class="banner" id="smsg"></div><button id="b-restart2" style="flex:0 0 auto;display:none">Restart now</button></div>
</section>
<div class="toast" id="toast"></div>
<script>
const $=id=>document.getElementById(id);
let S=null,tSpeed=2,tInc=0,lim={max_kmh:18,max_incline:15,heartbeat_s:20,speed_presets:'',incline_presets:''},dirty=0,sendT=null,
 logNext=0,logLines=[],hist=[],okAt=0,rangeMin=15,presetKey='',tab='workout';
const pad=n=>String(n).padStart(2,'0');
const fmtT=s=>{s=Math.max(0,s|0);const h=s/3600|0,m=(s%3600)/60|0;return h?h+':'+pad(m)+':'+pad(s%60):m+':'+pad(s%60)};
const fmtPace=kmh=>{if(!(kmh>=1))return'–';const s=Math.round(3600/kmh);return(s/60|0)+':'+pad(s%60)};
function toast(t){const e=$('toast');e.textContent=t;e.classList.add('show');clearTimeout(e._t);e._t=setTimeout(()=>e.classList.remove('show'),2200)}
function banner(el,t,kind){el.textContent=t||'';el.className='banner'+(t?' show '+(kind||'err'):'')}
function pill(id,cls){$(id).className='pill '+cls}
async function api(u,body){try{const r=await fetch(u,{method:'POST',body});const t=await r.text();let j={};try{j=JSON.parse(t)}catch(e){}
 if(!r.ok)return{ok:false,error:j.error||t||('HTTP '+r.status)};return Object.assign({ok:true},j)}catch(e){return{ok:false,error:'No connection: '+e}}}
async function post(u){const r=await api(u);banner($('msg'),r.ok?'':r.error);return r.ok}
// tabs
function show(p){if(!$('p-'+p))p='workout';tab=p;document.querySelectorAll('.page').forEach(e=>e.classList.toggle('act',e.id==='p-'+p));
 document.querySelectorAll('#nav button').forEach(b=>b.classList.toggle('act',b.dataset.p===p));location.hash=p;
 if(p==='graph')draw();if(p==='log')renderLog();if(p==='settings')loadSettings();if(p==='bridge')loadSvc();if(p==='stats')loadHist();if(p==='workout')spark()}
document.querySelectorAll('#nav button').forEach(b=>b.onclick=()=>show(b.dataset.p));
// control
const running=()=>S&&S.control&&(S.control.phase==='running'||S.control.phase==='starting');
const appRun=()=>S&&S.app_connected&&!running()&&metrics(S).speed>0;
const clampSp=v=>Math.min(lim.max_kmh,Math.max(1,Math.round(v*10)/10)),clampIn=v=>Math.min(lim.max_incline,Math.max(0,Math.round(v)));
function showTargets(){$('tsp').innerHTML=tSpeed.toFixed(1)+'<small> km/h</small>';$('tin').innerHTML=tInc+'<small> %</small>';
 document.querySelectorAll('#spchips button').forEach(b=>b.classList.toggle('sel',+b.dataset.v===tSpeed));
 document.querySelectorAll('#inchips button').forEach(b=>b.classList.toggle('sel',+b.dataset.v===tInc))}
function setTarget(sp,inc){tSpeed=clampSp(sp);tInc=clampIn(inc);showTargets();dirty=Date.now();
 if(running()||appRun()){clearTimeout(sendT);sendT=setTimeout(()=>post('/api/control/target?speed='+tSpeed+'&incline='+tInc),350)}}
document.querySelectorAll('[data-sp]').forEach(b=>b.onclick=()=>setTarget(tSpeed+ +b.dataset.sp,tInc));
document.querySelectorAll('[data-in]').forEach(b=>b.onclick=()=>setTarget(tSpeed,tInc+ +b.dataset.in));
function chips(){const key=lim.speed_presets+'|'+lim.incline_presets+'|'+lim.max_kmh+'|'+lim.max_incline;if(key===presetKey)return;presetKey=key;
 const L=(s,max)=>String(s||'').split(',').map(Number).filter(v=>!isNaN(v)&&v<=max);
 $('spchips').innerHTML=L(lim.speed_presets,lim.max_kmh).map(v=>'<button data-v="'+v+'">'+v+'</button>').join('');
 $('inchips').innerHTML=L(lim.incline_presets,lim.max_incline).map(v=>'<button data-v="'+v+'">'+v+' %</button>').join('');
 $('spchips').querySelectorAll('button').forEach(b=>b.onclick=()=>setTarget(+b.dataset.v,tInc));
 $('inchips').querySelectorAll('button').forEach(b=>b.onclick=()=>setTarget(tSpeed,+b.dataset.v));showTargets()}
$('b-stop').onclick=()=>{post('/api/control/stop');toast('STOP sent')};
$('b-pause').onclick=()=>{post('/api/control/stop?pause=1');toast('Pause sent')};
$('b-arm').onclick=()=>post(S&&S.control.armed?'/api/control/disarm':'/api/control/arm').then(refresh);
$('b-start').onclick=async()=>{if(await post('/api/control/start?speed='+tSpeed)){toast('Starting at '+tSpeed.toFixed(1)+' km/h');
 if(tInc)setTimeout(()=>post('/api/control/target?speed='+tSpeed+'&incline='+tInc),300)}refresh()};
document.addEventListener('keydown',e=>{if(/INPUT|SELECT|TEXTAREA/.test(e.target.tagName)||tab!=='workout'&&e.key!=='Escape')return;
 if(e.key===' '||e.key==='Escape'){e.preventDefault();$('b-stop').click()}
 else if(e.key==='ArrowUp'){e.preventDefault();setTarget(tSpeed+.1,tInc)}else if(e.key==='ArrowDown'){e.preventDefault();setTarget(tSpeed-.1,tInc)}
 else if(e.key==='ArrowRight')setTarget(tSpeed,tInc+1);else if(e.key==='ArrowLeft')setTarget(tSpeed,tInc-1)});
// live data
function metrics(j){const f=j.ftms_data||{},s=j.fitshow_status||{},fr=o=>o.age_ms!==undefined&&o.age_ms<5000,F=fr(f)?f:{},X=fr(s)?s:{};
 return{speed:F.kmh??X.kmh??0,inc:F.incline_pct??X.incline??0,dist:F.distance_m??X.distance_raw??0,secs:F.seconds??X.seconds??0,
 kcal:F.kcal??0,hr:(j.hr_strap&&j.hr_strap.bpm)||F.hr||X.hr||0,steps:X.steps??0,state:X.state||(F.kmh>0?'running':'–'),src:[fr(f)?'FTMS':null,fr(s)?'FitShow':null].filter(Boolean).join(' + ')}}
function render(j){S=j;const c=j.control,m=metrics(j);lim=c.limits||lim;chips();
 if(!render.done){render.done=1;tSpeed=clampSp(lim.start_kmh||c.target_kmh||2);showTargets()}
 $('ver').textContent='v'+j.version+(j.update&&j.update.available?' · update '+j.update.latest:'');$('tmname').textContent=j.connected?(j.treadmill||'').replace(/^connected to /,''):'';$('hbs').textContent=lim.heartbeat_s;
 pill('p-tm',j.connected?'on':'off');pill('p-app',j.app_connected?'on':'');
 pill('p-mqtt',(j.mqtt||'').startsWith('connected')?'on':(j.mqtt==='disabled'?'':'off'));
 pill('p-wifi',j.rssi>-70?'on':j.rssi>-82?'warn':'off');$('wifit').textContent=j.rssi+' dBm';
 $('speed').innerHTML=m.speed.toFixed(1)+'<small>km/h</small>';
 const st=$('state');st.textContent=j.connected?m.state:'not connected';st.className='state'+(m.state==='running'?' run':(m.state==='stop'||m.state==='start')?' stop':'');
 $('phase').textContent='control: '+c.phase+(c.protocol!=='none'?' ('+c.protocol+')':'');
 $('t-inc').innerHTML=(+m.inc).toFixed(0)+'<small>%</small>';$('t-dist').innerHTML=(m.dist/1000).toFixed(2)+'<small>km</small>';
 $('t-time').textContent=fmtT(m.secs);$('t-pace').innerHTML=fmtPace(m.speed)+'<small>/km</small>';
 $('t-kcal').innerHTML=m.kcal+'<small>kcal</small>';$('t-hr').innerHTML=(m.hr||'–')+'<small>bpm</small>';$('t-steps').textContent=m.steps;
 $('t-avg').innerHTML=(m.secs>5&&m.dist?(m.dist/m.secs*3.6).toFixed(1):'–')+'<small>km/h</small>';
 const f=j.ftms_data||{},X=[['Elevation',f.elev_m,'m'],['Power',f.power_w,'W'],['MET',f.met,''],['kcal/h',f.kcal_h,''],
  ['Remaining',f.remaining_s!==undefined?fmtT(f.remaining_s):undefined,''],['Training',j.ftms_status&&j.ftms_status.training,'']].filter(x=>x[1]!==undefined&&x[1]!=='');
 $('xtiles').style.display=X.length?'':'none';
 $('xtiles').innerHTML=X.map(x=>'<div class="tile"><div class="l">'+x[0]+'</div><div class="v">'+String(x[1]).replace(/</g,'&lt;')+'<small>'+x[2]+'</small></div></div>').join('');
 const fs=j.fitshow_status||{},pb=$('prob');
 if(j.connected&&(fs.state_code===5||fs.state_code===6))banner(pb,fs.state_code===5?('Treadmill FAULT'+(fs.code!==undefined?' (code '+fs.code+')':'')+': check the console.'):'Safety key removed or treadmill in sleep mode.');
 else banner(pb,'');
 $('src').textContent=m.src?('Data: '+m.src+(j.app_connected?' · FitShow app connected through the bridge':'')):'No live data';
 const arm=$('b-arm'),needArm=lim.require_arm!==false;arm.style.display=needArm?'':'none';$('armhint').style.display=needArm?'':'none';arm.classList.toggle('armed',c.armed);arm.textContent=c.armed?('Armed '+fmtT(c.armed_left_s)):'Arm';
 $('b-start').disabled=!((c.armed||!needArm)&&c.phase==='idle'&&j.connected&&!j.app_connected);
 if(running()&&Date.now()-dirty>4000){tSpeed=clampSp(c.target_kmh);tInc=clampIn(c.target_incline);showTargets()}
 else if(appRun()&&Date.now()-dirty>4000){tSpeed=clampSp(m.speed);tInc=clampIn(m.inc);showTargets()}
 const msg=$('msg');if(j.app_connected&&!running())banner(msg,(appRun()?'FitShow app workout: speed and incline changes here are sent to the treadmill too. ':'The FitShow app is connected: start the workout in the app. ')+'STOP here always works.','info');
 else if(msg.classList.contains('info'))banner(msg,'');
 if(running())fetch('/api/control/heartbeat',{method:'POST'});
 const kv=[['Treadmill',j.treadmill],['FitShow relay',j.relay],['Home Assistant',j.mqtt],['IP address',j.ip],['Wi-Fi signal',j.rssi+' dBm'],
  ['Uptime',fmtT(j.uptime_s)],['Free memory',Math.round(j.heap/1024)+' kB'],['Firmware',j.version+' ('+j.build+')'],['Last control event',c.last_event],
  ['Limits',lim.max_kmh+' km/h · incline '+lim.max_incline+' · '+(lim.max_run_s?lim.max_run_s/60+' min':'no time limit')+' · auto-stop '+lim.heartbeat_s+' s']];
 $('sys').innerHTML=kv.map(([k,v])=>'<div>'+k+'</div><div>'+String(v??'–').replace(/&/g,'&amp;').replace(/</g,'&lt;')+'</div>').join('');
 const T=j.stats;if(T){const hm=s=>(s/3600|0)+' h '+pad((s%3600)/60|0)+' min';
  $('st-km').innerHTML=T.total_km.toFixed(1)+'<small>km</small>';$('st-time').textContent=hm(T.total_time_s);
  $('st-kcal').innerHTML=Math.round(T.total_kcal)+'<small>kcal</small>';$('st-steps').textContent=T.total_steps;$('st-wo').textContent=T.workouts;
  const kvs=(o,rows)=>rows.map(([k,v])=>'<div>'+k+'</div><div>'+v+'</div>').join('');
  $('st-cur').innerHTML=T.active&&T.current?kvs(T.current,[['Distance',T.current.km.toFixed(2)+' km'],['Time',fmtT(T.current.time_s)],['Calories',T.current.kcal+' kcal'],['Max speed',T.current.max_kmh+' km/h']]):'<div>–</div><div>no workout running</div>';
  const L=T.last;$('st-last').innerHTML=L?kvs(L,[['Distance',L.km.toFixed(2)+' km'],['Time',fmtT(L.time_s)],['Calories',L.kcal+' kcal'],['Steps',L.steps],
   ['Average speed',L.avg_kmh+' km/h'],['Max speed',L.max_kmh+' km/h'],['Ended',L.ended_s_ago!==undefined?fmtT(L.ended_s_ago)+' ago':'before the last restart']]):'<div>–</div><div>none yet</div>'}
 renderMaint(j.maint);renderUpd(j.update);
 const now=Date.now();hist.push([now,m.speed,+m.inc,m.hr]);while(hist.length&&now-hist[0][0]>3600000)hist.shift();
 if(tab==='workout')spark();if(tab==='graph')draw()}
async function refresh(){try{const r=await fetch('/api/status',{cache:'no-store'});render(await r.json());okAt=Date.now()}catch(e){}}
// charts
function plot(cv,minutes,axes){const d=devicePixelRatio||1,w=cv.clientWidth,h=cv.clientHeight;if(!w||!h)return;cv.width=w*d;cv.height=h*d;
 const g=cv.getContext('2d');g.scale(d,d);const now=Date.now(),span=minutes*60000,pts=hist.filter(p=>now-p[0]<=span);
 const L=axes?38:0,R=axes?32:0,T=axes?10:2,B=axes?20:2,W=w-L-R,H=h-T-B;
 const ms=Math.max(4,Math.ceil(Math.max(0,...pts.map(p=>p[1]))+1)),mi=Math.max(4,Math.ceil(Math.max(0,...pts.map(p=>p[2]))+1));
 if(axes){g.strokeStyle='#2a313b';g.fillStyle='#8a94a3';g.font='11px system-ui';g.lineWidth=1;
  for(let i=0;i<=4;i++){const y=T+H*i/4;g.beginPath();g.moveTo(L,y);g.lineTo(L+W,y);g.stroke();
   g.fillText((ms*(1-i/4)).toFixed(ms<10?1:0),4,y+4);g.fillText((mi*(1-i/4)).toFixed(0),L+W+6,y+4)}
  const step=minutes/5;for(let k=0;k<=5;k++){const x=L+W*(1-k/5);g.fillText(k?('−'+(k*step)+'m'):'now',x-(k?14:22),h-5)}}
 const X=t=>L+W*(1-(now-t)/span);
 const line=(idx,max,col,fill)=>{const q=pts.filter(p=>idx!==3||p[3]>0);if(q.length<2)return;g.beginPath();
  q.forEach((p,i)=>{const y=T+H*(1-p[idx]/max);i?g.lineTo(X(p[0]),y):g.moveTo(X(p[0]),y)});g.strokeStyle=col;g.lineWidth=2;g.stroke();
  if(fill){g.lineTo(X(q[q.length-1][0]),T+H);g.lineTo(X(q[0][0]),T+H);g.closePath();g.fillStyle=fill;g.fill()}};
 line(1,ms,'#4cc2ff','rgba(76,194,255,.13)');line(2,mi,'#f5b942');if(axes)line(3,220,'#ff5a5f')}
const spark=()=>plot($('spark'),5,false),draw=()=>plot($('chart'),rangeMin,true);
document.querySelectorAll('#range button').forEach(b=>b.onclick=()=>{rangeMin=+b.dataset.m;
 document.querySelectorAll('#range button').forEach(x=>x.classList.toggle('act',x===b));draw()});
window.addEventListener('resize',()=>{spark();draw()});
// log
const logCls=l=>/fail|error|lost|refused|NOT /i.test(l)?'e':/CONTROL|STOP|START/.test(l)?'c':/APP->|RELAY/.test(l)?'a':/MQTT/.test(l)?'m':'';
function renderLog(){if(tab!=='log')return;const f=$('flt').value.toLowerCase(),el=$('log');
 el.innerHTML=logLines.filter(l=>!f||l.toLowerCase().includes(f)).map(l=>{const c=logCls(l),t=l.replace(/&/g,'&amp;').replace(/</g,'&lt;');
  return c?'<span class="'+c+'">'+t+'</span>':t}).join('\n');if($('follow').checked)el.scrollTop=el.scrollHeight}
async function pollLog(){try{const r=await fetch('/api/log?since='+logNext,{cache:'no-store'});const t=await r.text();const n=+r.headers.get('X-Log-Next');
 if(n)logNext=n;const add=t.split('\n').filter(Boolean);if(add.length){logLines=logLines.concat(add).slice(-800);renderLog()}}catch(e){}}
$('flt').oninput=renderLog;
// bridge
let svcLoaded=0;async function loadSvc(){if(svcLoaded)return;try{$('svc').textContent=await (await fetch('/services')).text();svcLoaded=1}catch(e){}}
$('b-send').onclick=async()=>{const r=await fetch('/send?hex='+encodeURIComponent($('hex').value),{redirect:'manual'});toast(r.status>=400?await r.text():'Sent, see the Log tab')};
async function restart(){if(!confirm('Restart the bridge? The page reconnects by itself in about 20 s.'))return;const r=await api('/api/restart');
 toast(r.ok?'Restarting…':r.error)}
$('b-restart').onclick=restart;$('b-restart2').onclick=restart;
// settings
const SK=['require_arm','max_speed','max_incline','max_run_min','start_speed','heartbeat_s','speed_presets','incline_presets','bridge_name','relay_enabled','ftms_mode','treadmill_address','hr_enabled','hr_address','hr_to_apps','maint_km','maint_days','update_check','timezone','mqtt_host','mqtt_port','mqtt_user','wifi_ssid'];
async function loadSettings(force){if(loadSettings.done&&!force)return;try{const j=await (await fetch('/api/settings',{cache:'no-store'})).json();
 SK.forEach(k=>{const e=$('s-'+k);if(e)e.value=(k==='relay_enabled'||k==='require_arm'||k==='hr_enabled'||k==='hr_to_apps'||k==='update_check')?(j[k]?'1':'0'):j[k]});
 $('s-mqtt_password').placeholder=j.mqtt_password_set?'unchanged (set)':'not set';
 ['mqtt_password','admin_password','admin_password2','wifi_password'].forEach(k=>$('s-'+k).value='');$('s-wifi_password').placeholder=j.wifi_password_set?'unchanged (set)':'unchanged';loadSettings.done=1;banner($('smsg'),'')}catch(e){banner($('smsg'),'Could not load settings')}}
$('b-reload').onclick=()=>loadSettings(true);
async function loadHist(){try{const l=await (await fetch('/api/history',{cache:'no-store'})).json();
 $('st-hist').innerHTML=l.length?'<tr><th>Start</th><th>Time</th><th>km</th><th>kcal</th><th>Steps</th><th>Avg</th><th>Max</th><th>Export</th></tr>'+l.map(w=>'<tr><td>'+(w.start?w.start.slice(0,16).replace('T',' '):'?')+'</td><td>'+fmtT(w.time_s)+'</td><td>'+w.km.toFixed(2)+'</td><td>'+w.kcal+'</td><td>'+w.steps+'</td><td>'+w.avg_kmh.toFixed(1)+'</td><td>'+w.max_kmh.toFixed(1)+'</td><td>'+(w.tcx?'<a href="/api/workout.tcx?start='+w.id+'">TCX</a>':'–')+'</td></tr>').join(''):'<tr><td class="note">No workouts yet.</td></tr>'}catch(e){}}
$('b-stset').onclick=async()=>{const T=S&&S.stats||{},v=(id,d)=>$(id).value===''?d:$(id).value;
 const fd=new URLSearchParams({km:v('sx-km',T.total_km||0),kcal:v('sx-kcal',Math.round(T.total_kcal||0)),hours:v('sx-h',Math.round((T.total_time_s||0)/3600))});
 const r=await api('/api/stats/set',fd);banner($('stmsg'),r.ok?'Totals set.':r.error,r.ok?'okb':'err');refresh()};
$('b-streset').onclick=async()=>{if(!confirm('Reset ALL totals and the last workout to 0? This cannot be undone.'))return;
 const r=await api('/api/stats/reset');banner($('stmsg'),r.ok?'All totals reset.':r.error,r.ok?'okb':'err');refresh()};
$('b-findhr').onclick=async()=>{const L=$('hrlist');L.innerHTML='<span class="note">Searching…</span>';
 try{await fetch('/api/hr/devices?scan=1',{cache:'no-store'});await new Promise(r=>setTimeout(r,10500));
 const l=await (await fetch('/api/hr/devices',{cache:'no-store'})).json();
 L.innerHTML=l.length?'':'<span class="note">No strap found. Is the strap on "on" and saved, and is it worn / broadcasting?</span>';
 l.forEach(t=>{const b=document.createElement('button');b.type='button';b.textContent=(t.name||'?')+' · '+t.address+' · '+t.rssi+' dBm';
  b.onclick=()=>{$('s-hr_address').value=t.address};L.appendChild(b)})}catch(e){L.innerHTML=''}};
$('b-findtm').onclick=async()=>{try{const l=await (await fetch('/api/treadmills',{cache:'no-store'})).json();
 $('tmlist').innerHTML=l.length?'':'<span class="note">None seen yet (the list fills while the bridge is searching).</span>';
 l.forEach(t=>{const b=document.createElement('button');b.type='button';b.textContent=(t.name||'?')+' · '+t.address+' · '+t.rssi+' dBm'+(t.fitshow?' · FitShow':'')+(t.ftms?' · FTMS':'');
  b.onclick=()=>{$('s-treadmill_address').value=t.address};$('tmlist').appendChild(b)})}catch(e){}};
$('b-save').onclick=async()=>{const p1=$('s-admin_password').value,p2=$('s-admin_password2').value;
 if(p1!==p2)return banner($('smsg'),'The two passwords are not the same');
 const fd=new URLSearchParams();SK.forEach(k=>fd.append(k,$('s-'+k).value));
 if($('s-mqtt_password').value)fd.append('mqtt_password',$('s-mqtt_password').value);if($('s-wifi_password').value)fd.append('wifi_password',$('s-wifi_password').value);if(p1)fd.append('admin_password',p1);
 const r=await api('/api/settings',fd);if(!r.ok)return banner($('smsg'),r.error);
 banner($('smsg'),r.restart_needed?'Saved. Some changes take effect after a restart.':'Saved.','okb');$('b-restart2').style.display=r.restart_needed?'':'none';
 presetKey='';loadSettings(true);refresh()};
$('b-defaults').onclick=async()=>{if(!confirm('Reset all settings to the firmware defaults?'))return;const r=await api('/api/settings/reset');
 if(r.ok){banner($('smsg'),'Defaults restored. Restart to apply everything.','okb');$('b-restart2').style.display='';loadSettings(true)}else banner($('smsg'),r.error)};
// maintenance, firmware, backup
const E=s=>String(s??'–').replace(/&/g,'&amp;').replace(/</g,'&lt;');
const kvh=rows=>rows.map(([k,v])=>'<div>'+k+'</div><div>'+v+'</div>').join('');
const ago=s=>s<90?s+' s ago':s<5400?Math.round(s/60)+' min ago':Math.round(s/3600)+' h ago';
function renderMaint(M){if(!M)return;const b=$('b-maint');
 if(!M.enabled){$('st-maint').innerHTML=kvh([['Reminder','off (set an interval in Settings)']]);b.disabled=true;return}b.disabled=false;
 const r=[['Status',M.due?'<b style="color:var(--warn)">due now</b>':'ok']];
 if(M.km_left!==undefined)r.push(['Distance left',M.km_left>=0?M.km_left.toFixed(1)+' km':'overdue by '+(-M.km_left).toFixed(1)+' km']);
 if(M.days_left!==undefined)r.push(['Days left',M.days_left>=0?M.days_left:'overdue by '+(-M.days_left)+' days']);
 r.push(['Since last time',M.km_since.toFixed(1)+' km'+(M.last?' · '+E(M.last.slice(0,10)):'')]);$('st-maint').innerHTML=kvh(r)}
function renderUpd(U){if(!U)return;
 $('upd').innerHTML=kvh([['Installed',E(U.current)],['Latest release',U.latest?E(U.latest)+(U.release_url?' · <a href="'+E(U.release_url)+'" target="_blank" rel="noopener">release notes</a>':''):'–'],
  ['Status',E(U.state)+(U.progress!==undefined?' ('+U.progress+' %)':'')],['Last check',U.checked?E(U.checked.slice(0,16).replace('T',' ')):'–'],['Automatic check',U.auto?'weekly (Sunday night)':'off']]);
 const i=$('b-updinst');i.style.display=U.available?'':'none';i.textContent='Install '+U.latest;i.disabled=U.busy;$('b-updchk').disabled=U.busy}
$('b-maint').onclick=async()=>{if(!confirm('Mark the maintenance as done? The next interval starts now.'))return;
 const r=await api('/api/maintenance/done');banner($('mtmsg'),r.ok?'Done. New interval started.':r.error,r.ok?'okb':'err');refresh()};
$('b-updchk').onclick=async()=>{if(!confirm('The bridge restarts for about 30 seconds to check GitHub (Bluetooth is off meanwhile). Continue?'))return;
 const r=await api('/api/update/check');banner($('updmsg'),r.ok?'Checking… the bridge is back in about 30 s.':r.error,r.ok?'info':'err')};
$('b-updinst').onclick=async()=>{const U=S&&S.update||{};if(!confirm('Install firmware '+U.latest+'? The bridge downloads it, then restarts (about 1 minute).'))return;
 const r=await api('/api/update/install');banner($('updmsg'),r.ok?'Installing… the page reconnects after the restart.':r.error,r.ok?'info':'err')};
$('b-restore').onclick=async()=>{const f=$('rs-file').files[0],c=$('rs-cnt').checked;if(!f)return banner($('bkmsg'),'Choose a backup file first');
 if(!confirm('Restore the settings from '+f.name+'?'+(c?' The counters are replaced too.':'')))return;
 const r=await api('/api/restore'+(c?'?counters=1':''),await f.text());
 banner($('bkmsg'),r.ok?(r.restart_needed?'Restored. Restart the bridge to apply everything.':'Restored.'):r.error,r.ok?'okb':'err');
 if(r.ok){$('b-restart2').style.display=r.restart_needed?'':'none';loadSettings(true);refresh()}};
// start
show((location.hash||'#workout').slice(1).replace(/[^a-z]/g,'')||'workout');
refresh();pollLog();setInterval(refresh,1000);setInterval(pollLog,2000);
setInterval(()=>{if(Date.now()-okAt>4000){pill('p-tm','off');$('state').textContent='bridge not reachable'}},1000);
</script></body></html>)WEBUI";

// First-start / Wi-Fi setup page at /setup (also the captive portal of the setup hotspot).
static const char kSetupHtml[] PROGMEM = R"WEBUI(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Treadmill Bridge setup</title>
<style>
:root{--bg:#0f1216;--card:#181c22;--card2:#1f242c;--line:#2a313b;--txt:#e7ebf0;--mut:#8a94a3;--acc:#4cc2ff;--ok:#3ccf7e;--bad:#ff5a5f}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--txt);font:15px/1.45 system-ui,-apple-system,Segoe UI,Roboto,sans-serif}
main{max-width:460px;margin:0 auto;padding:20px}h1{font-size:20px;margin:6px 0 2px}p{color:var(--mut);margin:4px 0 14px}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:16px;margin-bottom:14px}
.card h2{font-size:12px;text-transform:uppercase;letter-spacing:.08em;color:var(--mut);margin:0 0 10px}
label{display:block;font-size:13px;color:var(--mut);margin:10px 0 4px}
input,select,button{font:inherit;width:100%;border-radius:10px;border:1px solid var(--line);background:var(--card2);color:var(--txt);padding:10px}
button{cursor:pointer}.prim{background:var(--ok);border-color:var(--ok);color:#06140c;font-weight:700;margin-top:6px}
.nets{display:flex;flex-direction:column;gap:6px;max-height:240px;overflow:auto}
.nets button{display:flex;justify-content:space-between;text-align:left}.nets button.sel{border-color:var(--acc);color:var(--acc)}
.mut{color:var(--mut);font-size:13px}.msg{padding:10px;border-radius:10px;margin-top:10px;display:none}
.msg.err{display:block;background:#3a1517;color:#ffb3b5}.msg.ok{display:block;background:#123323;color:#a6f0c6}
a{color:var(--acc)}
</style></head><body><main>
<h1>Treadmill Bridge setup</h1>
<p id="intro">Connect the bridge to your Wi-Fi and choose a password.</p>
<div class="card"><h2>Status</h2><div id="st" class="mut">loading…</div></div>
<div class="card" id="pwcard"><h2>Admin password</h2>
 <div class="mut" id="pwhint">Used for the web page (user <b>admin</b>) and firmware updates. At least 8 characters.</div>
 <label for="a1">Password</label><input id="a1" type="password" autocomplete="new-password">
 <label for="a2">Repeat</label><input id="a2" type="password" autocomplete="new-password"></div>
<div class="card"><h2>Wi-Fi network</h2>
 <div class="nets" id="nets"><div class="mut">Searching…</div></div>
 <button id="rescan" style="margin-top:8px">Search again</button>
 <label for="ssid">Network name</label><input id="ssid" autocomplete="off">
 <label for="wp">Wi-Fi password</label><input id="wp" type="password" autocomplete="off">
 <div class="mut" style="margin-top:6px">Leave the network empty to keep the current one.</div></div>
<button class="prim" id="save">Save and connect</button>
<div class="msg" id="msg"></div>
<p class="mut" style="margin-top:16px"><a href="/">Open the dashboard</a></p>
</main><script>
const $=id=>document.getElementById(id);let W={};
const esc=s=>String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;');
function msg(t,ok){const m=$('msg');m.textContent=t;m.className='msg '+(ok?'ok':'err')}
async function status(){try{W=await (await fetch('/api/wifi',{cache:'no-store'})).json();
 $('st').innerHTML=(W.connected?'Connected to <b>'+esc(W.ssid)+'</b> ('+W.rssi+' dBm). Address: <a href="http://'+W.ip+'/">http://'+W.ip+'/</a>':'Not connected to Wi-Fi')+
 (W.hotspot?'<br>Setup hotspot: <b>'+esc(W.hotspot_name)+'</b>':'');
 $('pwhint').innerHTML=W.password_set?'A password is set. Fill in only to change it.':'Used for the web page (user <b>admin</b>) and firmware updates. At least 8 characters.';
 $('intro').textContent=W.password_set?'Change the Wi-Fi network or password.':'Welcome! Choose a password and connect the bridge to your Wi-Fi.'}catch(e){}}
async function scan(){$('nets').innerHTML='<div class="mut">Searching…</div>';for(let i=0;i<20;i++){
 try{const j=await (await fetch('/api/wifi/scan',{cache:'no-store'})).json();if(!j.scanning){
  const n=(j.networks||[]).sort((a,b)=>b.rssi-a.rssi);$('nets').innerHTML=n.length?'':'<div class="mut">No networks found</div>';
  n.forEach(x=>{const b=document.createElement('button');b.innerHTML='<span>'+esc(x.ssid)+(x.open?' (open)':'')+'</span><span class="mut">'+x.rssi+' dBm</span>';
   b.onclick=()=>{$('ssid').value=x.ssid;document.querySelectorAll('.nets button').forEach(e=>e.classList.toggle('sel',e===b));$('wp').focus()};$('nets').appendChild(b)});return}}catch(e){}
 await new Promise(r=>setTimeout(r,1000))}$('nets').innerHTML='<div class="mut">Search failed</div>'}
$('rescan').onclick=scan;
$('save').onclick=async()=>{const a1=$('a1').value,a2=$('a2').value;
 if(a1!==a2)return msg('The two passwords are not the same');if(!W.password_set&&a1.length<8)return msg('Choose a password of at least 8 characters');
 const fd=new URLSearchParams();if(a1)fd.append('admin_password',a1);fd.append('ssid',$('ssid').value);fd.append('wifi_password',$('wp').value);
 try{const r=await fetch('/api/setup',{method:'POST',body:fd});const j=await r.json();if(!r.ok)return msg(j.error||'Failed');
  msg($('ssid').value?'Saved. Connecting to '+$('ssid').value+'… the new address appears above (up to 30 s).':'Saved.',true);
  for(let i=0;i<30;i++){await new Promise(r=>setTimeout(r,1000));await status();if(W.connected&&W.ssid===$('ssid').value)break}}catch(e){msg('No connection to the bridge: '+e)}};
status();scan();setInterval(status,5000);
</script></body></html>)WEBUI";
