# ESP32 Agent Traffic Light

A WS2812 strip driven by an ESP32 that shows what your Claude Code agents are doing.

```
3 idle agents:                 [green][green][green]
agent 1 starts 2 sub-agents:   [red][purple][purple][green][green]
agent 3 needs permission:      [red][purple][purple][green][amber blink]
```

| LED | Meaning |
|---|---|
| Red (breathing by default) | Primary agent busy |
| Green | Primary agent idle |
| Amber (blinking) | Agent is waiting for you (permission prompt / question) |
| Dim purple | A sub-agent running for the agent to its left |
| White on last LED | More agents + sub-agents than LEDs |
| Blue fast blink on LED 0 | Setup mode (connect to the `AgentLight-XXXX` Wi-Fi) |
| Amber slow blink on LED 0 | Connecting to Wi-Fi |
| Very dim white on LED 0 | Online, no agents reporting |

All colours, brightness, LED count etc. are configurable in the web UI. Each state (busy, idle, waiting,
sub-agent) has its own **breathes** checkbox; by default only busy is ticked. Ticking it makes that LED fade
smoothly instead of staying solid. For waiting, which blinks by default, ticking it replaces the blink with a
faster, deeper breathe. Settings saved by older firmware keep working: the old single breathe flag becomes busy's.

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

The hook script `hooks/agent-light.js` forwards Claude Code hook events to the light. It needs Node 18+
(uses the built-in `fetch`) and works the same on Windows, macOS and Linux.

### 1. Install Node 18+

- **Windows:** `winget install OpenJS.NodeJS.LTS` (or the installer from https://nodejs.org)
- **macOS:** `brew install node`
- **Linux:** your package manager (e.g. `sudo apt install nodejs`, if it is 18+) or [nvm](https://github.com/nvm-sh/nvm)

Check with `node --version`.

### 2. Clone and run the installer

```
git clone https://github.com/hyarionh/esp32-agent-traffic-light.git esp32-agent-traffic-light
cd esp32-agent-traffic-light
node tools/install-hooks.js 192.168.x.x
```

Same command on every OS. The argument is the light's IP (or hostname). It is optional; without it the hook
uses an existing config, else `agentlight.local`. Use the IP: mDNS lookups add latency to every hook and can
fail intermittently, so give the device a DHCP reservation. The installer:

- copies `hooks/agent-light.js` to `~/.claude/agent-light/agent-light.js`
  (`C:\Users\<you>\.claude\...` on Windows, `/Users/<you>/...` on macOS, `/home/<you>/...` on Linux), so the
  clone can be moved or deleted afterwards;
- merges the 8 hook entries (SessionStart, SessionEnd, UserPromptSubmit, PostToolUse, Notification, Stop,
  SubagentStart, SubagentStop) into the user settings file `~/.claude/settings.json`, leaving all other
  settings and hooks alone. An existing file is saved as `settings.json.bak` first, and the installer refuses
  to touch a settings file that isn't valid JSON;
- if a host was given, writes `{"host": "..."}` to `~/.agent-light.json`.

Re-running is safe: earlier agent-light entries are replaced, not duplicated. Re-run it after `git pull` to
update the installed copy of the script. Then restart Claude Code sessions / reload the VS Code window; each
session becomes one LED.

The host can also be set per shell with `AGENT_LIGHT_HOST=192.168.x.x`, which overrides `~/.agent-light.json`.

### 3. Verify

```
node tools/simulate.js 192.168.x.x
```

plays a scripted 3-agent scenario (or use "Add demo agent" in the web UI). The host defaults to
`$AGENT_LIGHT_HOST`, then `agentlight.local`. To check the real hook path, start a Claude Code session: its LED
should appear green.

### Uninstall

```
node tools/install-hooks.js --uninstall
```

removes the hook entries from `~/.claude/settings.json` (again backing it up as `.bak`). It leaves
`~/.claude/agent-light/` and `~/.agent-light.json` in place; delete them by hand if you want them gone.

### Manual install (fallback)

Merge the `hooks` block of `hooks/settings.example.json` into the user settings file
(`%USERPROFILE%\.claude\settings.json` on Windows, `~/.claude/settings.json` on macOS / Linux) or a project's
`.claude/settings.json`, and create `~/.agent-light.json` with `{"host": "192.168.x.x"}`. The example's
script path is the author's checkout, so edit every occurrence for your machine, using an absolute path with
forward slashes and no `~`:

| OS | Command |
|---|---|
| Windows | `node "C:/Users/<you>/.claude/agent-light/agent-light.js"` (or the file inside your clone) |
| macOS | `node "/Users/<you>/.claude/agent-light/agent-light.js"` |
| Linux | `node "/home/<you>/.claude/agent-light/agent-light.js"` |

Copy `hooks/agent-light.js` to that location yourself, or point at the file inside your clone.

The web server is asynchronous (ESPAsyncWebServer on AsyncTCP), so a burst of concurrent hooks is accepted at
once: 15 simultaneous POSTs are all answered in about 0.2 s. The ceiling is lwIP's 16 TCP connections in the
precompiled ESP32 core; beyond that a connection waits for a TCP retransmit (~1 s) rather than failing. The hook
still retries a failed POST once after 100-250 ms (900 ms timeout per attempt, under 2.5 s in total), e.g. across
a Wi-Fi blip. If the retry fails too, other events skip the network for 2 s; Stop, SessionStart and SessionEnd
are always sent. The hook always exits 0, silently.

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
sub-agents are still running). If that SubagentStop is lost, the LED goes out after 5 minutes (default) without any event
from that sub-agent; change it with "Sub-agent timeout (seconds)" in the web UI (10-3600, `subTimeoutSec`). Events for a sub-agent that stopped in the last 30 s are ignored, so a late tool event can't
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

## Limits

Compile-time limits in `src/main.cpp`: up to 300 LEDs (`MAX_LEDS`), 16 tracked sessions (`MAX_SESSIONS`) and
12 sub-agents per session (`MAX_SUBS`).

## Layout

```
src/main.cpp                  firmware (Wi-Fi, captive portal, API, session tracking, rendering)
src/web_ui.h                  embedded config page
hooks/agent-light.js          Claude Code hook forwarder
hooks/settings.example.json   hook entries for manual install (edit the path)
tools/install-hooks.js        installs / uninstalls the hooks for the current user
tools/simulate.js             scripted demo
platformio.ini                PlatformIO build + OTA environments
enclosure/                    3D-printable case: OpenSCAD model, STLs, print and assembly notes
.vscode/extensions.json       recommended VS Code extension (PlatformIO)
LICENSE                       MIT
```

## Enclosure

`enclosure/` holds a parametric OpenSCAD case (body, lid, white diffuser) for the ESP32 and strip, with
ready-made STLs. See `enclosure/README.md` for export commands, print settings and assembly order.

## License

[MIT](LICENSE), copyright (c) 2026 hyarionh.
