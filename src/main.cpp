// ESP32 Agent Traffic Light
//
// Shows the status of Claude Code agents / sub-agents on a WS2812 strip.
//   - Each primary agent (Claude Code session) = one LED: red busy, green idle, amber waiting for you.
//   - Each running sub-agent = an extra, dimmer purple LED right after its parent; everything shifts along.
//   - Wi-Fi + all settings are configured from a web page (captive portal on first boot).
//   - Claude Code hooks POST events to /api/event (see hooks/agent-light.js).
//   - Firmware can be updated over Wi-Fi with ArduinoOTA (password protected, see README).
//
// Tasks:
//   - loopTask (Arduino loop): HTTP server, Wi-Fi state machine, OTA, reboot / BOOT button.
//   - render task (core 1): owns `pixels`, draws a frame every 33 ms, purges stale sessions.
//     While an OTA update runs it draws a progress bar instead (see otaActive).
//   The session table is shared and guarded by `stateMutex`.

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <Adafruit_NeoPixel.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "web_ui.h"

// ---------------------------------------------------------------- limits / constants
#define MAX_LEDS      300
#define MAX_SESSIONS  16
#define MAX_SUBS      12
#define ID_LEN        40
#define RESET_PIN     0          // BOOT button on most dev boards: hold 5s to factory reset
#define RESET_HOLD_MS 5000
#define WIFI_TRY_MS   20000      // no connection for this long => bring up the setup AP (AP_STA)
#define WIFI_KICK_MS  10000      // link down this long without GOT_IP => WiFi.reconnect()
#define WIFI_KICK_GAP 15000      // ... at most once per this interval
#define WIFI_AP_RETRY_MS 45000   // in setup-AP fallback with saved credentials: retry the STA connection
#define HTTP_BACKLOG  12         // requested listen backlog; effectively 6, see AppServer
#define HTTP_PUMP_MS  20         // max time per loop() spent serving back-to-back HTTP connections
#define TOMBSTONES    8
#define TOMBSTONE_MS  60000      // events for an ended session are ignored this long (except SessionStart)
#define BUSY_TIMEOUT_MS 600000UL // BUSY with no events for 10 min => IDLE
#define FRAME_MS      33
#define RENDER_STACK  6144
#define OTA_PORT      3232
#define OTA_DEFAULT_PASS "agentlight"   // must match --auth in platformio.ini [env:esp32dev-ota]
#define OTA_COLOR     0x0030FF

// ---------------------------------------------------------------- config
struct Config {
  char ssid[33]     = "";
  char pass[65]     = "";
  char hostname[32] = "agentlight";
  char otaPass[33]  = OTA_DEFAULT_PASS;
  uint16_t ledCount = 30;
  uint8_t ledPin    = 18;
  uint8_t colorOrder = 0;          // index into ORDERS
  uint8_t maxBrightness = 64;      // 0-255, global cap
  uint8_t subDim    = 30;          // sub-agent LED brightness, % of a primary LED
  bool reverse      = false;
  bool pulse        = true;        // busy LEDs breathe slightly
  uint16_t staleMinutes = 30;      // forget sessions with no events for this long
  uint32_t colBusy    = 0xFF0000;
  uint32_t colIdle    = 0x00FF00;
  uint32_t colWaiting = 0xFFA000;
  uint32_t colSub     = 0x9020FF;
};

static const neoPixelType ORDERS[] = {NEO_GRB, NEO_RGB, NEO_BRG, NEO_RBG, NEO_GBR, NEO_BGR};
static const char* ORDER_NAMES[]   = {"GRB", "RGB", "BRG", "RBG", "GBR", "BGR"};

// WebServer tuned for bursts of concurrent hook POSTs.
// The listen backlog is raised above WiFiServer's default of 4, but the real ceiling is lwIP's accept
// mailbox (DEFAULT_ACCEPTMBOX_SIZE = 6 in the precompiled framework): at most ~6 completed handshakes can
// wait for accept(); the next one is reset. That can't be changed from here, so instead we keep the queue
// short: pump() serves connections back to back while any is pending (hasClient() also pulls one out of
// the mailbox early), bounded by a small time budget so Wi-Fi, OTA and the rest of loop() still run.
// The hook retries once on failure, which covers what still overflows.
class AppServer : public WebServer {
 public:
  AppServer(int port, uint8_t backlog) : WebServer(port) { _server = WiFiServer(port, backlog); }

  // A connection is being served or waiting to be accepted.
  bool pending() { return _currentStatus != HC_NONE || _server.hasClient(); }

  void pump(uint32_t budgetMs) {
    uint32_t t0 = millis();
    do {
      handleClient();
      if (!pending()) return;
    } while (millis() - t0 < budgetMs);
  }
};

Config cfg;
Preferences prefs;
Adafruit_NeoPixel pixels(30, 18, NEO_GRB + NEO_KHZ800);   // owned by the render task only
AppServer server(80, HTTP_BACKLOG);
DNSServer dns;

// ---------------------------------------------------------------- state
enum AgentState : uint8_t { ST_IDLE, ST_BUSY, ST_WAITING };

struct Session {
  bool used = false;
  char id[ID_LEN];
  AgentState state = ST_IDLE;
  uint32_t seq = 0;                 // creation order => stable LED positions
  uint32_t lastSeen = 0;            // millis() of the last event
  uint64_t lastTs = 0;              // newest client timestamp (ms) of an applied state-changing event
  uint64_t lastStopTs = 0;          // client timestamp of the last event that cleared sub-agents
  char subs[MAX_SUBS][ID_LEN];      // known sub-agent ids ("" = free slot)
  uint8_t anonSubs = 0;             // sub-agents reported without an id
};

struct Tombstone {
  char id[ID_LEN];
  uint32_t endedAt;
};

SemaphoreHandle_t stateMutex;       // guards sessions, seqCounter, tombstones
Session sessions[MAX_SESSIONS];
uint32_t seqCounter = 0;
Tombstone tombstones[TOMBSTONES];
uint8_t tombstoneNext = 0;

uint32_t frame[MAX_LEDS];           // last rendered frame (pre-brightness), written by the render task
volatile bool ledsReconfig = true;  // set by config changes, consumed by the render task
TaskHandle_t renderTaskHandle = nullptr;

struct StateLock {
  StateLock() { xSemaphoreTake(stateMutex, portMAX_DELAY); }
  ~StateLock() { xSemaphoreGive(stateMutex); }
};

enum WifiMode : uint8_t { W_CONNECTING, W_STA, W_AP };
volatile WifiMode wifiMode = W_CONNECTING;
uint32_t wifiStartedAt = 0;
uint32_t lastKickAt = 0;
bool apActive = false;
bool mdnsStarted = false;
bool otaStarted = false;            // ArduinoOTA.begin() done (once, on first STA connect)
volatile bool otaActive = false;    // update in progress: render task shows progress instead of agents
volatile uint8_t otaProgress = 0;   // 0-100
String apName;
uint32_t rebootAt = 0;

// ---------------------------------------------------------------- stats
volatile uint32_t eventsReceived = 0;
volatile uint32_t eventsBad = 0;
volatile uint32_t lastHandlerUs = 0;
volatile uint32_t maxHandlerUs = 0;
volatile uint32_t wifiDisconnects = 0;   // STA lost an established connection
volatile uint32_t wifiGotIp = 0;         // GOT_IP events
volatile uint32_t wifiLastGotIpAt = 0;
volatile uint32_t wifiLastDisconnectAt = 0;
volatile bool wifiHadIp = false;
uint32_t wifiReconnects = 0;             // forced WiFi.reconnect() calls

// ---------------------------------------------------------------- config persistence
void loadConfig() {
  prefs.begin("cfg", true);
  strlcpy(cfg.ssid, prefs.getString("ssid", "").c_str(), sizeof(cfg.ssid));
  strlcpy(cfg.pass, prefs.getString("pass", "").c_str(), sizeof(cfg.pass));
  strlcpy(cfg.hostname, prefs.getString("host", cfg.hostname).c_str(), sizeof(cfg.hostname));
  strlcpy(cfg.otaPass, prefs.getString("otapw", cfg.otaPass).c_str(), sizeof(cfg.otaPass));
  cfg.ledCount     = prefs.getUShort("leds", cfg.ledCount);
  cfg.ledPin        = prefs.getUChar("pin", cfg.ledPin);
  cfg.colorOrder    = prefs.getUChar("order", cfg.colorOrder);
  cfg.maxBrightness = prefs.getUChar("bright", cfg.maxBrightness);
  cfg.subDim        = prefs.getUChar("subdim", cfg.subDim);
  cfg.reverse       = prefs.getBool("rev", cfg.reverse);
  cfg.pulse         = prefs.getBool("pulse", cfg.pulse);
  cfg.staleMinutes  = prefs.getUShort("stale", cfg.staleMinutes);
  cfg.colBusy       = prefs.getUInt("cBusy", cfg.colBusy);
  cfg.colIdle       = prefs.getUInt("cIdle", cfg.colIdle);
  cfg.colWaiting    = prefs.getUInt("cWait", cfg.colWaiting);
  cfg.colSub        = prefs.getUInt("cSub", cfg.colSub);
  prefs.end();
  if (cfg.ledCount < 1 || cfg.ledCount > MAX_LEDS) cfg.ledCount = 30;
  if (cfg.colorOrder >= sizeof(ORDERS) / sizeof(ORDERS[0])) cfg.colorOrder = 0;
  if (!cfg.otaPass[0]) strlcpy(cfg.otaPass, OTA_DEFAULT_PASS, sizeof(cfg.otaPass));   // never run OTA unprotected
}

void saveConfig() {
  prefs.begin("cfg", false);
  prefs.putString("ssid", cfg.ssid);
  prefs.putString("pass", cfg.pass);
  prefs.putString("host", cfg.hostname);
  prefs.putString("otapw", cfg.otaPass);
  prefs.putUShort("leds", cfg.ledCount);
  prefs.putUChar("pin", cfg.ledPin);
  prefs.putUChar("order", cfg.colorOrder);
  prefs.putUChar("bright", cfg.maxBrightness);
  prefs.putUChar("subdim", cfg.subDim);
  prefs.putBool("rev", cfg.reverse);
  prefs.putBool("pulse", cfg.pulse);
  prefs.putUShort("stale", cfg.staleMinutes);
  prefs.putUInt("cBusy", cfg.colBusy);
  prefs.putUInt("cIdle", cfg.colIdle);
  prefs.putUInt("cWait", cfg.colWaiting);
  prefs.putUInt("cSub", cfg.colSub);
  prefs.end();
}

void factoryReset() {
  prefs.begin("cfg", false);
  prefs.clear();
  prefs.end();
  ESP.restart();
}

// ---------------------------------------------------------------- helpers
uint32_t parseColor(const char* s, uint32_t fallback) {
  if (!s) return fallback;
  if (*s == '#') s++;
  if (strlen(s) != 6) return fallback;
  char* end;
  uint32_t v = strtoul(s, &end, 16);
  return (*end == 0) ? v : fallback;
}

String colorHex(uint32_t c) {
  char b[8];
  snprintf(b, sizeof(b), "#%06x", (unsigned)(c & 0xFFFFFF));
  return String(b);
}

uint32_t scaleColor(uint32_t c, uint16_t pct) {  // pct 0-100
  uint32_t r = ((c >> 16) & 0xFF) * pct / 100;
  uint32_t g = ((c >> 8) & 0xFF) * pct / 100;
  uint32_t b = (c & 0xFF) * pct / 100;
  return (r << 16) | (g << 8) | b;
}

bool validPin(int p) { return p >= 0 && p <= 33 && !(p >= 6 && p <= 11); }

// Render task only.
void applyLeds() {
  pixels.updateType(ORDERS[cfg.colorOrder] + NEO_KHZ800);
  pixels.updateLength(cfg.ledCount);
  pixels.setPin(cfg.ledPin);
  pixels.setBrightness(cfg.maxBrightness);
  pixels.clear();
  pixels.show();
}

const char* stateName(AgentState s) {
  switch (s) {
    case ST_BUSY: return "busy";
    case ST_WAITING: return "waiting";
    default: return "idle";
  }
}

// ---------------------------------------------------------------- session tracking (caller holds stateMutex)
Session* findSession(const char* id, bool create) {
  for (auto& s : sessions)
    if (s.used && strcmp(s.id, id) == 0) return &s;
  if (!create) return nullptr;

  Session* slot = nullptr;
  for (auto& s : sessions)
    if (!s.used) { slot = &s; break; }
  if (!slot) {  // table full: evict the least recently seen
    slot = &sessions[0];
    for (auto& s : sessions)
      if (s.lastSeen < slot->lastSeen) slot = &s;
  }
  *slot = Session();
  slot->used = true;
  strlcpy(slot->id, id, ID_LEN);
  slot->seq = ++seqCounter;
  slot->lastSeen = millis();
  for (auto& sub : slot->subs) sub[0] = 0;
  return slot;
}

void clearSubs(Session* s, uint64_t ts) {
  for (auto& sub : s->subs) sub[0] = 0;
  s->anonSubs = 0;
  if (ts > s->lastStopTs) s->lastStopTs = ts;
}

uint8_t subCount(const Session& s) {
  uint8_t n = s.anonSubs;
  for (auto& sub : s.subs)
    if (sub[0]) n++;
  return n;
}

Tombstone* findTombstone(const char* id, uint32_t now) {
  for (auto& t : tombstones)
    if (t.id[0] && now - t.endedAt < TOMBSTONE_MS && !strcmp(t.id, id)) return &t;
  return nullptr;
}

void addTombstone(const char* id, uint32_t now) {
  Tombstone* t = findTombstone(id, now);
  if (!t) {
    t = &tombstones[tombstoneNext];
    tombstoneNext = (tombstoneNext + 1) % TOMBSTONES;
    strlcpy(t->id, id, ID_LEN);
  }
  t->endedAt = now;
}

// Maps a Claude Code hook event (or a plain "state") onto our session table.
// ts: client timestamp in ms (0 = none => plain arrival order).
void handleEvent(const char* sid, const char* ev, const char* state, const char* agentId, const char* notifType,
                 uint64_t ts) {
  if (!sid || !*sid) sid = "default";
  if (!ev) ev = "";
  if (!state) state = "";
  uint32_t now = millis();

  bool starting = !strcmp(ev, "SessionStart");
  bool ending = !strcmp(ev, "SessionEnd") || !strcmp(state, "end");

  // Late events for a session that just ended must not resurrect it.
  Tombstone* tomb = findTombstone(sid, now);
  if (tomb && !starting) return;
  if (tomb) tomb->id[0] = 0;

  if (ending) {
    Session* s = findSession(sid, false);
    if (s) {
      if (ts && ts < s->lastTs) return;   // older than what we already applied: out of order
      s->used = false;
    }
    addTombstone(sid, now);
    return;
  }

  Session* s = findSession(sid, true);
  s->lastSeen = now;

  bool subEvent = !strcmp(ev, "SubagentStart") || !strcmp(ev, "SubagentStop");
  if (!subEvent) {
    if (ts && ts < s->lastTs) return;     // stale state change
    if (ts) s->lastTs = ts;
  }

  // generic API: {"session_id":"x","state":"busy|idle|waiting"}
  if (*state) {
    if (!strcmp(state, "busy")) s->state = ST_BUSY;
    else if (!strcmp(state, "waiting")) s->state = ST_WAITING;
    else if (!strcmp(state, "idle")) { s->state = ST_IDLE; clearSubs(s, ts); }
  }

  if (starting) {
    s->state = ST_IDLE;
    clearSubs(s, ts);
  } else if (!strcmp(ev, "UserPromptSubmit") || !strcmp(ev, "PreToolUse") || !strcmp(ev, "PostToolUse")) {
    s->state = ST_BUSY;
  } else if (!strcmp(ev, "PermissionRequest")) {
    s->state = ST_WAITING;
  } else if (!strcmp(ev, "Notification")) {
    if (!notifType || !*notifType || !strcmp(notifType, "permission_prompt") || !strcmp(notifType, "elicitation_dialog"))
      s->state = ST_WAITING;
    else if (!strcmp(notifType, "idle_prompt"))
      s->state = ST_IDLE;
  } else if (!strcmp(ev, "Stop") || !strcmp(ev, "StopFailure")) {
    s->state = ST_IDLE;
    clearSubs(s, ts);
  } else if (!strcmp(ev, "SubagentStart")) {
    if (ts && ts < s->lastStopTs) return;  // started before the Stop that cleared sub-agents
    if (agentId && *agentId) {
      bool known = false;
      for (auto& sub : s->subs)
        if (!strcmp(sub, agentId)) known = true;
      if (!known)
        for (auto& sub : s->subs)
          if (!sub[0]) { strlcpy(sub, agentId, ID_LEN); break; }
    } else if (s->anonSubs < 255) {
      s->anonSubs++;
    }
  } else if (!strcmp(ev, "SubagentStop")) {
    if (agentId && *agentId) {
      for (auto& sub : s->subs)
        if (!strcmp(sub, agentId)) sub[0] = 0;
    } else if (s->anonSubs > 0) {
      s->anonSubs--;
    }
  }
}

// Caller holds stateMutex.
void purgeStale() {
  uint32_t now = millis();
  uint32_t limit = (uint32_t)cfg.staleMinutes * 60000UL;
  for (auto& s : sessions) {
    if (!s.used) continue;
    uint32_t quiet = now - s.lastSeen;
    if (cfg.staleMinutes && quiet > limit) { s.used = false; continue; }
    if (s.state == ST_BUSY && quiet > BUSY_TIMEOUT_MS) {   // missed Stop: don't stay red forever
      s.state = ST_IDLE;
      clearSubs(&s, 0);
    }
  }
}

// ---------------------------------------------------------------- rendering (render task)
struct SnapEntry {
  uint32_t seq;
  AgentState state;
  uint8_t subs;
};

void renderFrame() {
  static SnapEntry snap[MAX_SESSIONS];
  uint8_t count = 0;
  bool sta = wifiMode == W_STA;
  if (sta) {
    StateLock lock;
    for (auto& s : sessions)
      if (s.used) snap[count++] = {s.seq, s.state, subCount(s)};
  }
  // creation order (insertion sort, at most 16 entries)
  for (uint8_t i = 1; i < count; i++) {
    SnapEntry e = snap[i];
    int j = i - 1;
    while (j >= 0 && snap[j].seq > e.seq) { snap[j + 1] = snap[j]; j--; }
    snap[j + 1] = e;
  }

  uint32_t now = millis();
  uint16_t ledCount = cfg.ledCount;
  if (ledCount < 1 || ledCount > MAX_LEDS) ledCount = 1;
  memset(frame, 0, sizeof(uint32_t) * ledCount);
  uint16_t n = 0;
  bool overflow = false;

  auto put = [&](uint32_t c) {
    if (n < ledCount) frame[n++] = c;
    else overflow = true;
  };

  if (!sta) {
    // network status on LED 0
    bool on;
    uint32_t c;
    if (wifiMode == W_AP) { on = (now / 250) % 2; c = 0x0030FF; }       // fast blue blink: setup mode
    else                  { on = (now / 500) % 2; c = 0xFFA000; }       // amber blink: connecting
    frame[0] = on ? c : 0;
  } else {
    uint32_t sc = scaleColor(cfg.colSub, cfg.subDim);
    for (uint8_t k = 0; k < count; k++) {
      uint32_t c;
      switch (snap[k].state) {
        case ST_BUSY: {
          c = cfg.colBusy;
          if (cfg.pulse) {
            float ph = (sinf(now / 450.0f) + 1.0f) * 0.5f;       // 0..1
            c = scaleColor(c, 55 + (uint16_t)(ph * 45));         // 55..100 %
          }
          break;
        }
        case ST_WAITING:
          c = ((now / 400) % 2) ? cfg.colWaiting : scaleColor(cfg.colWaiting, 15);
          break;
        default: c = cfg.colIdle;
      }
      put(c);
      for (uint8_t i = 0; i < snap[k].subs; i++) put(sc);
    }
    if (n == 0) frame[0] = 0x101010;                              // connected, nothing running
    if (overflow) frame[ledCount - 1] = 0xFFFFFF;                 // more agents than LEDs
  }

  pixels.clear();
  bool rev = cfg.reverse;
  for (uint16_t i = 0; i < ledCount; i++) {
    uint16_t pos = rev ? ledCount - 1 - i : i;
    pixels.setPixelColor(pos, frame[i]);
  }
  pixels.show();
}

// OTA progress: blue fill proportional to progress, leading LED blinks. No stateMutex needed.
void renderOtaFrame() {
  uint16_t ledCount = cfg.ledCount;
  if (ledCount < 1 || ledCount > MAX_LEDS) ledCount = 1;
  uint8_t pct = otaProgress;
  if (pct > 100) pct = 100;
  uint16_t lit = (uint32_t)ledCount * pct / 100;
  bool blink = (millis() / 250) % 2;
  for (uint16_t i = 0; i < ledCount; i++)
    frame[i] = i < lit ? OTA_COLOR : (i == lit && blink) ? scaleColor(OTA_COLOR, 30) : 0;

  pixels.clear();
  bool rev = cfg.reverse;
  for (uint16_t i = 0; i < ledCount; i++) pixels.setPixelColor(rev ? ledCount - 1 - i : i, frame[i]);
  pixels.show();
}

void renderTask(void*) {
  pixels.begin();
  TickType_t wake = xTaskGetTickCount();
  uint32_t lastPurge = 0;
  for (;;) {
    if (ledsReconfig) { ledsReconfig = false; applyLeds(); }
    uint32_t now = millis();
    if (now - lastPurge >= 1000) {
      lastPurge = now;
      StateLock lock;
      purgeStale();
    }
    if (otaActive) renderOtaFrame();
    else renderFrame();
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(FRAME_MS));
  }
}

// ---------------------------------------------------------------- wifi
void onWifiEvent(arduino_event_id_t event) {   // runs in the Wi-Fi event task: counters only
  switch (event) {
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      if (wifiHadIp) { wifiHadIp = false; wifiDisconnects++; }
      wifiLastDisconnectAt = millis();
      break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      wifiHadIp = true;
      wifiGotIp++;
      wifiLastGotIpAt = millis();
      break;
    default: break;
  }
}

void startAP(bool keepTrying) {
  if (apActive) return;
  WiFi.mode(keepTrying ? WIFI_AP_STA : WIFI_AP);
  WiFi.setSleep(false);
  WiFi.softAP(apName.c_str());
  dns.start(53, "*", WiFi.softAPIP());
  apActive = true;
  wifiMode = W_AP;
  Serial.printf("Setup AP '%s' at %s\n", apName.c_str(), WiFi.softAPIP().toString().c_str());
}

// ---------------------------------------------------------------- OTA
// ArduinoOTA runs the whole upload synchronously inside ArduinoOTA.handle() (loop task). The callbacks
// below run there too. They only set flags; the render task owns the pixels and draws the progress.
void startOta() {
  if (otaStarted) return;   // the UDP listener survives Wi-Fi reconnects; begin() exactly once
  ArduinoOTA.setPort(OTA_PORT);
  ArduinoOTA.setHostname(cfg.hostname);
  ArduinoOTA.setPassword(cfg.otaPass);   // only takes effect before begin(): a change needs a reboot
  ArduinoOTA.setMdnsEnabled(false);      // we own MDNS (restarted on reconnect); see onConnected()
  ArduinoOTA.onStart([]() {
    otaProgress = 0;
    otaActive = true;
    Serial.println("OTA: start");
  });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    otaProgress = total ? (uint8_t)((uint64_t)done * 100 / total) : 0;
    // The update blocks loop(); keep serving queued HTTP requests (hooks, status) one at a time
    // so /api/event still gets an answer. Safe: handleClient() is not running when handle() is.
    server.handleClient();
  });
  ArduinoOTA.onEnd([]() {
    otaProgress = 100;
    Serial.println("OTA: done, rebooting");   // ArduinoOTA restarts the chip after this returns
  });
  ArduinoOTA.onError([](ota_error_t e) {
    otaActive = false;                        // back to normal rendering
    Serial.printf("OTA: error %u\n", (unsigned)e);
  });
  ArduinoOTA.begin();
  otaStarted = true;
}

void onConnected() {
  wifiMode = W_STA;
  if (apActive) {
    dns.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    apActive = false;
  }
  WiFi.setSleep(false);   // modem sleep delays/drops incoming packets during bursts
  if (mdnsStarted) MDNS.end();
  mdnsStarted = MDNS.begin(cfg.hostname);
  if (mdnsStarted) {
    MDNS.addService("http", "tcp", 80);
    MDNS.enableArduino(OTA_PORT, true);   // advertise the OTA endpoint (password required)
  }
  startOta();
  Serial.printf("Connected: %s  http://%s.local/\n", WiFi.localIP().toString().c_str(), cfg.hostname);
}

void wifiTick() {
  uint32_t now = millis();
  bool up = WiFi.status() == WL_CONNECTED;
  switch (wifiMode) {
    case W_CONNECTING:
      if (up) { onConnected(); break; }
      // auto-reconnect sometimes stalls: nudge it if the link has been down a while with no GOT_IP
      if (now - wifiStartedAt > WIFI_KICK_MS && (int32_t)(wifiLastGotIpAt - wifiStartedAt) < 0 &&
          (lastKickAt == 0 || now - lastKickAt >= WIFI_KICK_GAP)) {
        lastKickAt = now;
        wifiReconnects++;
        WiFi.reconnect();
      }
      if (now - wifiStartedAt > WIFI_TRY_MS) {
        startAP(true);
        lastKickAt = now;   // first setup-mode retry comes WIFI_AP_RETRY_MS from now
      }
      break;
    case W_STA:
      if (!up) { wifiMode = W_CONNECTING; wifiStartedAt = now; }
      break;
    case W_AP:
      dns.processNextRequest();
      if (up && cfg.ssid[0]) { onConnected(); break; }
      // Saved network but stuck in setup mode (e.g. the router was down for a while and auto-reconnect
      // stalled): retry the STA connection now and then. Skipped while a device is on the setup AP, since
      // a connect attempt can make the radio leave the AP channel. GOT_IP => onConnected() above.
      if (cfg.ssid[0] && now - lastKickAt >= WIFI_AP_RETRY_MS && WiFi.softAPgetStationNum() == 0) {
        lastKickAt = now;
        wifiReconnects++;
        WiFi.reconnect();
      }
      break;
  }
}

// ---------------------------------------------------------------- web handlers
// None of these hold stateMutex across server.send().
void sendJson(const JsonDocument& d, int code = 200) {
  String out;
  serializeJson(d, out);
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json", out);
}

void sendOk(bool reboot = false) {
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", reboot ? "{\"ok\":true,\"reboot\":true}" : "{\"ok\":true,\"reboot\":false}");
}

void sendErr(const char* msg, int code = 400) {
  JsonDocument d;
  d["ok"] = false;
  d["error"] = msg;
  sendJson(d, code);
}

void handleRoot() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html", WEB_UI);
}

void recordHandlerTime(uint32_t t0) {
  uint32_t dt = micros() - t0;
  lastHandlerUs = dt;
  if (dt > maxHandlerUs) maxHandlerUs = dt;
}

// Hot path: hooks fire this in bursts. Parse, update under the lock, reply with a constant.
void handleEventPost() {
  uint32_t t0 = micros();
  eventsReceived++;
  JsonDocument d;
  if (deserializeJson(d, server.arg("plain"))) {
    eventsBad++;
    sendErr("bad json");
    recordHandlerTime(t0);
    return;
  }
  uint64_t ts = 0;
  JsonVariantConst tv = d["ts"];
  if (tv.is<double>()) {
    double v = tv.as<double>();
    if (v > 0) ts = (uint64_t)v;
  }
  {
    StateLock lock;
    handleEvent(d["session_id"] | "default", d["hook_event_name"] | d["event"] | "", d["state"] | "",
                d["agent_id"] | "", d["notification_type"] | "", ts);
  }
  sendOk();
  recordHandlerTime(t0);
}

void handleStateGet() {
  struct Row { char id[9]; AgentState state; uint8_t subs; uint32_t age; };
  Row rows[MAX_SESSIONS];
  uint8_t count = 0;
  uint32_t now = millis();
  {
    StateLock lock;
    for (auto& s : sessions) {
      if (!s.used) continue;
      Row& r = rows[count++];
      strlcpy(r.id, s.id, sizeof(r.id));
      r.state = s.state;
      r.subs = subCount(s);
      r.age = (now - s.lastSeen) / 1000;
    }
  }

  JsonDocument d;
  JsonObject w = d["wifi"].to<JsonObject>();
  w["mode"] = wifiMode == W_STA ? "station" : wifiMode == W_AP ? "setup-ap" : "connecting";
  w["ssid"] = cfg.ssid;
  w["ip"] = wifiMode == W_STA ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  w["rssi"] = WiFi.RSSI();
  w["ap"] = apName;
  d["uptime"] = millis() / 1000;
  d["heap"] = ESP.getFreeHeap();
  d["leds"] = cfg.ledCount;

  JsonArray arr = d["sessions"].to<JsonArray>();
  for (uint8_t i = 0; i < count; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = rows[i].id;
    o["state"] = stateName(rows[i].state);
    o["subs"] = rows[i].subs;
    o["age"] = rows[i].age;
  }
  // frame[] is written by the render task; a torn read only affects the preview of one frame.
  JsonArray px = d["pixels"].to<JsonArray>();
  for (uint16_t i = 0; i < cfg.ledCount; i++) px.add(colorHex(frame[i]));
  sendJson(d);
}

// Lightweight health / diagnostics (no pixel array).
void handleStatusGet() {
  uint16_t nBusy = 0, nIdle = 0, nWaiting = 0, nSubs = 0;
  {
    StateLock lock;
    for (auto& s : sessions) {
      if (!s.used) continue;
      if (s.state == ST_BUSY) nBusy++;
      else if (s.state == ST_WAITING) nWaiting++;
      else nIdle++;
      nSubs += subCount(s);
    }
  }
  JsonDocument d;
  d["mode"] = wifiMode == W_STA ? "station" : wifiMode == W_AP ? "setup-ap" : "connecting";
  JsonObject c = d["sessions"].to<JsonObject>();
  c["busy"] = nBusy;
  c["waiting"] = nWaiting;
  c["idle"] = nIdle;
  c["subs"] = nSubs;
  d["overall"] = nWaiting ? "waiting" : nBusy ? "busy" : nIdle ? "idle" : "none";
  d["uptime_s"] = millis() / 1000;
  d["events_received"] = eventsReceived;
  d["events_bad"] = eventsBad;
  d["max_handler_us"] = maxHandlerUs;
  d["last_handler_us"] = lastHandlerUs;
  d["rssi"] = WiFi.RSSI();
  d["free_heap"] = ESP.getFreeHeap();
  d["min_free_heap"] = ESP.getMinFreeHeap();
  d["wifi_disconnects"] = wifiDisconnects;
  d["reconnects"] = wifiReconnects;
  d["wifi_got_ip"] = wifiGotIp;
  d["render_stack_free"] = renderTaskHandle ? uxTaskGetStackHighWaterMark(renderTaskHandle) : 0;
  d["ota_enabled"] = otaStarted;
  d["ota_active"] = otaActive;
  if (otaActive) d["ota_progress"] = otaProgress;
  if (server.arg("reset") == "1") maxHandlerUs = 0;
  sendJson(d);
}

void handleConfigGet() {
  JsonDocument d;
  d["ssid"] = cfg.ssid;
  d["hasPass"] = cfg.pass[0] != 0;
  d["hostname"] = cfg.hostname;
  d["otaPassDefault"] = strcmp(cfg.otaPass, OTA_DEFAULT_PASS) == 0;   // never echo the password itself
  d["ledCount"] = cfg.ledCount;
  d["ledPin"] = cfg.ledPin;
  d["colorOrder"] = ORDER_NAMES[cfg.colorOrder];
  d["maxBrightness"] = cfg.maxBrightness;
  d["subDim"] = cfg.subDim;
  d["reverse"] = cfg.reverse;
  d["pulse"] = cfg.pulse;
  d["staleMinutes"] = cfg.staleMinutes;
  d["colBusy"] = colorHex(cfg.colBusy);
  d["colIdle"] = colorHex(cfg.colIdle);
  d["colWaiting"] = colorHex(cfg.colWaiting);
  d["colSub"] = colorHex(cfg.colSub);
  d["maxLeds"] = MAX_LEDS;
  sendJson(d);
}

void handleConfigPost() {
  JsonDocument d;
  if (deserializeJson(d, server.arg("plain"))) return sendErr("bad json");
  bool reboot = false;

  if (d["ssid"].is<const char*>()) {
    const char* ssid = d["ssid"];
    const char* pass = d["pass"] | "";
    if (*ssid && strcmp(ssid, cfg.ssid) != 0) {          // new network: password applies (may be empty = open)
      strlcpy(cfg.ssid, ssid, sizeof(cfg.ssid));
      strlcpy(cfg.pass, pass, sizeof(cfg.pass));
      reboot = true;
    } else if (*pass) {                                   // same network, new password
      strlcpy(cfg.pass, pass, sizeof(cfg.pass));
      reboot = true;
    }
  }
  if (d["hostname"].is<const char*>()) {
    char h[32];
    const char* src = d["hostname"];
    size_t j = 0;
    for (size_t i = 0; src[i] && j < sizeof(h) - 1; i++) {
      char c = tolower(src[i]);
      if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') h[j++] = c;
    }
    h[j] = 0;
    if (j && strcmp(h, cfg.hostname) != 0) { strlcpy(cfg.hostname, h, sizeof(cfg.hostname)); reboot = true; }
  }
  if (d["otaPass"].is<const char*>()) {                   // empty = keep current
    const char* p = d["otaPass"];
    if (strlen(p) >= sizeof(cfg.otaPass)) return sendErr("OTA password too long (max 32)");
    if (*p && strcmp(p, cfg.otaPass) != 0) { strlcpy(cfg.otaPass, p, sizeof(cfg.otaPass)); reboot = true; }
  }
  if (d["ledCount"].is<int>()) cfg.ledCount = constrain((int)d["ledCount"], 1, MAX_LEDS);
  if (d["ledPin"].is<int>()) {
    int p = d["ledPin"];
    if (!validPin(p)) return sendErr("invalid GPIO pin (use 0-33, not 6-11)");
    cfg.ledPin = p;
  }
  if (d["colorOrder"].is<const char*>()) {
    const char* o = d["colorOrder"];
    for (uint8_t i = 0; i < sizeof(ORDERS) / sizeof(ORDERS[0]); i++)
      if (!strcmp(o, ORDER_NAMES[i])) cfg.colorOrder = i;
  }
  if (d["maxBrightness"].is<int>()) cfg.maxBrightness = constrain((int)d["maxBrightness"], 1, 255);
  if (d["subDim"].is<int>()) cfg.subDim = constrain((int)d["subDim"], 1, 100);
  if (d["reverse"].is<bool>()) cfg.reverse = d["reverse"];
  if (d["pulse"].is<bool>()) cfg.pulse = d["pulse"];
  if (d["staleMinutes"].is<int>()) cfg.staleMinutes = constrain((int)d["staleMinutes"], 0, 1440);
  if (d["colBusy"].is<const char*>()) cfg.colBusy = parseColor(d["colBusy"], cfg.colBusy);
  if (d["colIdle"].is<const char*>()) cfg.colIdle = parseColor(d["colIdle"], cfg.colIdle);
  if (d["colWaiting"].is<const char*>()) cfg.colWaiting = parseColor(d["colWaiting"], cfg.colWaiting);
  if (d["colSub"].is<const char*>()) cfg.colSub = parseColor(d["colSub"], cfg.colSub);

  saveConfig();
  ledsReconfig = true;   // render task re-applies LED settings
  if (reboot) rebootAt = millis() + 1200;
  sendOk(reboot);
}

void handleScan() {
  if (otaActive) return sendErr("OTA update in progress", 503);   // a scan would stall the upload
  int n = WiFi.scanNetworks();
  JsonDocument d;
  JsonArray arr = d.to<JsonArray>();
  for (int i = 0; i < n; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = WiFi.SSID(i);
    o["rssi"] = WiFi.RSSI(i);
    o["open"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();
  sendJson(d);
}

void handleNotFound() {
  if (apActive) {  // captive portal: send everything to the setup page
    server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
    server.send(302, "text/plain", "");
  } else {
    server.send(404, "text/plain", "not found");
  }
}

void setupRoutes() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/event", HTTP_POST, handleEventPost);
  server.on("/api/state", HTTP_GET, handleStateGet);
  server.on("/api/status", HTTP_GET, handleStatusGet);
  server.on("/api/config", HTTP_GET, handleConfigGet);
  server.on("/api/config", HTTP_POST, handleConfigPost);
  server.on("/api/scan", HTTP_GET, handleScan);
  server.on("/api/clear", HTTP_POST, []() {
    {
      StateLock lock;
      for (auto& s : sessions) s.used = false;
    }
    sendOk();
  });
  server.on("/api/reboot", HTTP_POST, []() { rebootAt = millis() + 500; sendOk(true); });
  server.on("/api/reset", HTTP_POST, []() { sendOk(true); delay(200); factoryReset(); });
  server.onNotFound(handleNotFound);
  server.enableDelay(false);   // loop() paces itself; don't sleep 1 ms per idle handleClient()
  server.begin();
}

// ---------------------------------------------------------------- arduino entry points
void setup() {
  Serial.begin(115200);
  pinMode(RESET_PIN, INPUT_PULLUP);
  loadConfig();
  stateMutex = xSemaphoreCreateMutex();

  uint8_t mac[6];
  WiFi.macAddress(mac);
  char nm[24];
  snprintf(nm, sizeof(nm), "AgentLight-%02X%02X", mac[4], mac[5]);
  apName = nm;

  xTaskCreatePinnedToCore(renderTask, "render", RENDER_STACK, nullptr, 2, &renderTaskHandle, 1);

  WiFi.onEvent(onWifiEvent);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.setHostname(cfg.hostname);
  if (cfg.ssid[0]) {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.begin(cfg.ssid, cfg.pass);
    wifiMode = W_CONNECTING;
    wifiStartedAt = millis();
  } else {
    startAP(false);  // no credentials yet: go straight to setup mode
  }
  setupRoutes();
}

void loop() {
  static uint32_t resetHeldSince = 0;

  server.pump(HTTP_PUMP_MS);   // drain queued connections (bounded)
  ArduinoOTA.handle();   // no-op until started; cheap when idle, blocks for the duration of an upload
  wifiTick();

  uint32_t now = millis();
  if (rebootAt && (int32_t)(now - rebootAt) >= 0) ESP.restart();

  // hold BOOT for 5s => factory reset
  if (digitalRead(RESET_PIN) == LOW) {
    if (!resetHeldSince) resetHeldSince = now;
    else if (now - resetHeldSince > RESET_HOLD_MS) factoryReset();
  } else {
    resetHeldSince = 0;
  }
  if (!server.pending()) delay(1);   // connections waiting: go straight back to accepting them
}
