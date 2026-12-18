#pragma once
#include <Arduino.h>

// After a workout: uploads (Strava, intervals.icu, Runalyze, SportTracks, Smashrun), a webhook and a notification
// (ntfy, Pushover, Telegram).
// Strava / SportTracks / Smashrun: the user's own API client (id + secret in the settings) and a one-time "Connect".
// intervals.icu / Runalyze: a personal API key / token.
// HTTPS next to Bluetooth only fits for light (ECDSA) certificate chains and only while the largest free block is big
// enough: intervals.icu, Runalyze and ntfy.sh then go while the bridge keeps running (Bluetooth scans and MQTT paused
// for those seconds); plain http:// (webhook, own ntfy server) always does. The rest runs in a short "upload mode"
// without Bluetooth: the bridge restarts, sends everything waiting, and restarts again. Only while the belt is idle and
// no app is connected.

enum UploadSvc : uint8_t {
  SVC_STRAVA = 0,
  SVC_ICU,
  SVC_RUNALYZE,
  SVC_SPORTTRACKS,
  SVC_SMASHRUN,
  SVC_WEBHOOK,
  SVC_NOTIFY,
  SVC_COUNT
};
const int SVC_CLOUD = SVC_WEBHOOK;  // services before this one have a column in the workout history

bool uploadSvcFromName(const String& name, UploadSvc& out);  // strava, icu, runalyze, sporttracks, smashrun, webhook, notify

void stravaSetup();
void stravaLoop();
bool stravaModePending();
void stravaModeRun();  // never returns

// A workout just ended (called by stats): queued for every service that is set up (uploads: with auto-upload on).
void stravaWorkoutFinished(uint32_t start, uint32_t timeS);

// Connect (Strava, SportTracks, Smashrun): the service's address to send the browser to. redirect = where the service
// sends the browser back (/strava for Strava, /oauth for the others).
bool stravaAuthorizeUrl(UploadSvc svc, const String& redirect, String& url, String& error);
// After approving: the code (a pasted address, or the callback's query). svc -1 = from the query's state.
// Exchanged in upload mode. On success svc is the service it belonged to.
// needState: the browser came back by itself (GET /strava, /oauth, which any website could open): only with the
// state of this bridge's own Connect click. A pasted code (POST, same site) may come without one.
bool stravaSetCode(int& svc, const String& pastedOrQuery, String& error, bool needState = false);
bool stravaUpload(UploadSvc svc, uint32_t start, String& error);  // queue + send soon (history button, test)
void stravaDisconnect(UploadSvc svc);
bool stravaTlsTest(const String& to, bool allRoots, String& json, String& err);  // diagnostic
String stravaJson();                        // all services
String stravaHistoryField(uint32_t start);  // ,"strava":"…","icu":"…",… for /api/history ("" when nothing to show)
void stravaForget(uint32_t start);  // a workout deleted from the history: drop it from every upload list
