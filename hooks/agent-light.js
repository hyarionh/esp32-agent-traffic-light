#!/usr/bin/env node
// Claude Code hook -> ESP32 Agent Traffic Light forwarder.
// Reads the hook JSON from stdin, trims it to the few fields the light needs and POSTs it.
// Never fails and never blocks Claude for long: errors are swallowed, and after a failure
// we skip the network for 5s so an unplugged light doesn't slow every hook down.
//
// Target host: $AGENT_LIGHT_HOST, else "host" in ~/.agent-light.json, else agentlight.local

const fs = require('fs');
const os = require('os');
const path = require('path');

const TIMEOUT_MS = 800;
const BACKOFF_MS = 5000;
const failFile = path.join(os.tmpdir(), 'agent-light.fail');

function done() { process.exit(0); }

function host() {
  if (process.env.AGENT_LIGHT_HOST) return process.env.AGENT_LIGHT_HOST;
  try {
    const c = JSON.parse(fs.readFileSync(path.join(os.homedir(), '.agent-light.json'), 'utf8'));
    if (c.host) return c.host;
  } catch {}
  return 'agentlight.local';
}

try {
  if (Date.now() - fs.statSync(failFile).mtimeMs < BACKOFF_MS) done();
} catch {}

let input = {};
try { input = JSON.parse(fs.readFileSync(0, 'utf8')); } catch { done(); }

const body = JSON.stringify({
  session_id: input.session_id,
  hook_event_name: input.hook_event_name,
  agent_id: input.agent_id,
  notification_type: input.notification_type,
  ts: Date.now(),
});

fetch(`http://${host()}/api/event`, {
  method: 'POST',
  headers: { 'Content-Type': 'application/json' },
  body,
  signal: AbortSignal.timeout(TIMEOUT_MS),
})
  .then(done)
  .catch(() => {
    try { fs.writeFileSync(failFile, String(Date.now())); } catch {}
    done();
  });
