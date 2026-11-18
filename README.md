# ESP32 Agent Traffic Light

A WS2812 strip driven by an ESP32 that shows what your Claude Code agents are doing.

```
3 idle agents:                 [green][green][green]
agent 1 starts 2 sub-agents:   [red][purple][purple][green][green]
agent 3 needs permission:      [red][purple][purple][green][amber blink]
```

| LED | Meaning |
|---|---|
| Red (breathing) | Primary agent busy |
| Green | Primary agent idle |
| Amber (blinking) | Agent is waiting for you (permission prompt / question) |
| Dim purple | A sub-agent running for the agent to its left |
| White on last LED | More agents + sub-agents than LEDs |
| Blue fast blink on LED 0 | Setup mode (connect to the `AgentLight-XXXX` Wi-Fi) |
| Amber slow blink on LED 0 | Connecting to Wi-Fi |
| Very dim white on LED 0 | Online, no agents reporting |

All colours, brightness, LED count etc. are configurable in the web UI.

## Hardware

- ESP32 dev board (tested target: generic ESP32 / Ai-Thinker NodeMCU-32S style, `esp32dev`)
- WS2812 / WS2812B / NeoPixel strip
- Wiring: strip **DIN -> GPIO18** (configurable), **GND -> GND**, **5V -> 5V**
- Recommended: 330 ohm resistor in series on the data line, 1000 uF capacitor across strip power.
- Power: USB can only really feed ~10-15 LEDs at low brightness. For longer strips, use a separate 5V supply
  and share GND with the ESP32. The default max brightness (64/255) keeps current modest.
- Pins to avoid: GPIO 0, 2, 12, 15 (boot strapping), 6-11 (flash), 34-39 (input only).
  If your board is an ESP32-CAM or an A1S audio kit, check which GPIOs are actually broken out and free.

## Build & flash

Install [PlatformIO](https://platformio.org/install/ide?install=vscode) (VS Code extension) then:

```
pio run -t upload
pio device monitor
```

## OTA updates

After the first flash over USB, later firmware can be uploaded over Wi-Fi (ArduinoOTA, port 3232):

```
pio run -e esp32dev-ota -t upload
```

- **Password:** OTA is password protected. The default is `agentlight` - change it in the web UI
  (Device > OTA update password; the device reboots) and set the same value in `--auth=` under
  `[env:esp32dev-ota]` in `platformio.ini`. Factory reset restores the default.
- **mDNS on Windows:** if `agentlight.local` doesn't resolve, pass the IP instead:
  `pio run -e esp32dev-ota -t upload --upload-port 192.168.x.x`.
- **Firewall:** espota makes the ESP32 connect *back* to your PC, so allow inbound UDP/TCP on port 3232 (or
  Python / the PlatformIO env) in the Windows firewall, otherwise the upload stalls after "Authenticating...OK".
- During the update the strip shows a blue progress bar; the device reboots when done. On failure normal display
  resumes. The HTTP API (including `/api/event`) keeps being served during the upload; `/api/scan` answers 503.

## First-time setup (no hard-coded Wi-Fi)

1. Power the board. With no saved Wi-Fi it opens an access point called `AgentLight-XXXX`.
2. Join it from your phone/PC. The config page opens automatically (or go to http://192.168.4.1).
3. Scan, pick your network, enter the password, name the device, **Save Wi-Fi & reboot**.
4. It joins your network and is reachable at **http://agentlight.local** (or the hostname you chose).
5. Set LED count, pin, colour order, brightness, colours on the same page.

Factory reset: hold the BOOT button for 5 seconds (or use the button in the UI).
If saved Wi-Fi can't be reached for 20s the setup AP comes back automatically.

## Connect Claude Code

The hook script `hooks/agent-light.js` forwards Claude Code hook events to the light (needs Node 18+).

1. Open `hooks/settings.example.json`, fix the path if you cloned elsewhere, and merge its `hooks` block into
   `~/.claude/settings.json` (applies to every VS Code window) or a project's `.claude/settings.json`.
2. Point the hook at the light's IP address: create `~/.agent-light.json` containing `{"host": "192.168.x.x"}`
   (or set `AGENT_LIGHT_HOST=192.168.x.x`). This is recommended over `agentlight.local`: mDNS lookups add latency
   to every hook and can fail intermittently. Give the device a DHCP reservation so the IP stays fixed.
3. Restart Claude Code sessions. Each session/VS Code window becomes one LED.

The web server is asynchronous (ESPAsyncWebServer on AsyncTCP), so a burst of concurrent hooks is accepted at
once: 15 simultaneous POSTs are all answered in about 0.2 s. The ceiling is lwIP's 16 TCP connections in the
precompiled ESP32 core; beyond that a connection waits for a TCP retransmit (~1 s) rather than failing. The hook
still retries a failed POST once after 100-250 ms (900 ms timeout per attempt, under 2.5 s in total), e.g. across
a Wi-Fi blip. If the retry fails too, other events skip the network for 2 s; Stop, SessionStart and SessionEnd
are always sent. The hook always exits 0, silently.

Test without Claude: `node tools/simulate.js` (or "Add demo agent" in the web UI).

### Event mapping

| Hook | Effect |
|---|---|
| SessionStart | Agent appears, idle |
| UserPromptSubmit, PostToolUse | busy |
| Notification (permission / question) | waiting |
| Stop | idle; running sub-agents keep their purple LED |
| SubagentStart / SubagentStop | add / remove a purple LED |
| Any other event with an `agent_id` (a sub-agent's own tool calls) | keeps that sub-agent's LED on; parent state unchanged |
| SessionEnd | agent removed |

Sessions with no events for `staleMinutes` (default 30) are dropped, so crashed windows don't linger.
A sub-agent only ends with its own SubagentStop (Claude Code sends the parent's Stop while background
sub-agents are still running). If that SubagentStop is lost, the LED goes out after 2 minutes without any event
from that sub-agent. Events for a sub-agent that stopped in the last 30 s are ignored, so a late tool event can't
bring it back; a SubagentStop for an unknown sub-agent does nothing.

## HTTP API

`POST /api/event` with JSON — either a Claude hook payload
`{"session_id":"x","hook_event_name":"Stop"}` or a generic one `{"session_id":"x","state":"busy|idle|waiting|end"}`
(so other tools can use it too). An optional `ts` (client time in ms, the hook sends `Date.now()`) lets the light
ignore events that arrive out of order; without it events apply in arrival order. Late events for a session that
ended in the last 60s are ignored (except `SessionStart`), and an agent stuck busy for 10 minutes with no events
drops back to idle.

`GET /api/status` is a light health check (no pixel array): Wi-Fi mode, session counts per state, overall
state, uptime, events received / bad, last and max `/api/event` handler time in µs, RSSI, free / min free heap,
Wi-Fi disconnects and forced reconnects, free stack of the render and HTTP (`async_tcp`) tasks
(`render_stack_free`, `http_stack_free`, bytes; the latter is 0 until the first request), the HTTP listen backlog
(`http_backlog`), and OTA state (`ota_enabled`, `ota_active`, `ota_progress` while active).
`GET /api/status?reset=1` resets the max handler time.

POST bodies are limited to 2 KB (413 otherwise) and must be JSON sent as `application/json` or `text/plain`
(`curl -H "Content-Type: application/json" -d '{...}'`).

Also: `GET /api/state`, `GET|POST /api/config`, `GET /api/scan` (non-blocking: answers 202 `[]` while a scan
runs, poll again for the list), `POST /api/clear`, `POST /api/reboot`, `POST /api/reset`.

No authentication on the HTTP API (OTA uploads do need the OTA password) — keep it on your trusted LAN.

## Layout

```
src/main.cpp          firmware (Wi-Fi, captive portal, API, session tracking, rendering)
src/web_ui.h          embedded config page
hooks/agent-light.js  Claude Code hook forwarder
tools/simulate.js     scripted demo
```
