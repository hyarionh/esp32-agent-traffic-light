#!/usr/bin/env node
// Claude Code hook -> ESP32 Agent Traffic Light forwarder.
// Reads the hook JSON from stdin, trims it to the few fields the light needs and POSTs it.
// Never fails and never blocks Claude for long: errors are swallowed and the whole run is capped at ~2.5s.
// A failed POST is retried once after a short random delay (the light accepts only ~6 queued connections,
// so a burst of hooks can overflow it). If the retry fails too, ordinary events skip the network for 2s so an
// unplugged light doesn't slow every hook down; Stop / SessionStart / SessionEnd are always attempted, since
// losing one of those leaves the LED in the wrong state.
//
// Target host: $AGENT_LIGHT_HOST, else "host" in ~/.agent-light.json, else agentlight.local

const fs = require('fs');
const os = require('os');
const path = require('path');

const TIMEOUT_MS = 900;          // per attempt
const BUDGET_MS = 2500;          // whole run, both attempts included
const RETRY_MIN_MS = 100;
const RETRY_MAX_MS = 250;
const BACKOFF_MS = 2000;
const ALWAYS_SEND = new Set(['Stop', 'StopFailure', 'SessionStart', 'SessionEnd']);
const failFile = path.join(os.tmpdir(), 'agent-light.fail');
const started = Date.now();

function done() { process.exit(0); }

function host() {
  if (process.env.AGENT_LIGHT_HOST) return process.env.AGENT_LIGHT_HOST;
  try {
    const c = JSON.parse(fs.readFileSync(path.join(os.homedir(), '.agent-light.json'), 'utf8'));
    if (c.host) return c.host;
  } catch {}
  return 'agentlight.local';
}

function inBackoff() {
  try { return Date.now() - fs.statSync(failFile).mtimeMs < BACKOFF_MS; } catch { return false; }
}

let input = {};
try { input = JSON.parse(fs.readFileSync(0, 'utf8')); } catch { done(); }

if (!ALWAYS_SEND.has(input.hook_event_name) && inBackoff()) done();

const url = `http://${host()}/api/event`;
const body = JSON.stringify({
  session_id: input.session_id,
  hook_event_name: input.hook_event_name,
  agent_id: input.agent_id,
  notification_type: input.notification_type,
  ts: Date.now(),
});

async function post() {
  const left = BUDGET_MS - (Date.now() - started);
  if (left < 100) throw new Error('budget');
  const res = await fetch(url, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body,
    signal: AbortSignal.timeout(Math.min(TIMEOUT_MS, left)),
  });
  await res.arrayBuffer().catch(() => {});
  if (res.status >= 500) throw new Error(`HTTP ${res.status}`);
}

(async () => {
  try {
    await post();
  } catch {
    await new Promise((r) => setTimeout(r, RETRY_MIN_MS + Math.random() * (RETRY_MAX_MS - RETRY_MIN_MS)));
    try {
      await post();
    } catch {
      try { fs.writeFileSync(failFile, String(Date.now())); } catch {}
      return;
    }
  }
  try { fs.unlinkSync(failFile); } catch {}   // light reachable again: end any backoff early
})().catch(() => {}).finally(done);
