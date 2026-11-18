#!/usr/bin/env node
// Installs the Agent Traffic Light hooks globally for Claude Code on this machine.
//   node tools/install-hooks.js [light-host-or-ip]      install / update
//   node tools/install-hooks.js --uninstall             remove
// - copies hooks/agent-light.js to ~/.claude/agent-light/
// - merges hook entries into ~/.claude/settings.json (backup: settings.json.bak), leaving everything else alone
// - optionally saves the light's host/IP to ~/.agent-light.json
// Safe to re-run.

const fs = require('fs');
const os = require('os');
const path = require('path');

const EVENTS = ['SessionStart', 'SessionEnd', 'UserPromptSubmit', 'PostToolUse', 'Notification', 'Stop', 'SubagentStart', 'SubagentStop'];
const MARK = 'agent-light.js';

const claudeDir = path.join(os.homedir(), '.claude');
const settingsPath = path.join(claudeDir, 'settings.json');
const destDir = path.join(claudeDir, 'agent-light');
const destScript = path.join(destDir, 'agent-light.js');
const uninstall = process.argv.includes('--uninstall');
const host = process.argv.slice(2).find(a => !a.startsWith('--'));

let settings = {};
if (fs.existsSync(settingsPath)) {
  const raw = fs.readFileSync(settingsPath, 'utf8');
  try { settings = JSON.parse(raw); }
  catch (e) { console.error(`Cannot parse ${settingsPath} (${e.message}). Fix it first; nothing changed.`); process.exit(1); }
  fs.writeFileSync(settingsPath + '.bak', raw);
}
settings.hooks = settings.hooks || {};

// drop any previous agent-light entries
for (const ev of Object.keys(settings.hooks)) {
  settings.hooks[ev] = (settings.hooks[ev] || []).filter(
    g => !(g.hooks || []).some(h => (h.command || '').includes(MARK)));
  if (!settings.hooks[ev].length) delete settings.hooks[ev];
}

if (!uninstall) {
  fs.mkdirSync(destDir, { recursive: true });
  fs.copyFileSync(path.join(__dirname, '..', 'hooks', 'agent-light.js'), destScript);
  const command = `node "${destScript.replace(/\\/g, '/')}"`;
  for (const ev of EVENTS) {
    settings.hooks[ev] = settings.hooks[ev] || [];
    settings.hooks[ev].push({ hooks: [{ type: 'command', command }] });
  }
  if (host) fs.writeFileSync(path.join(os.homedir(), '.agent-light.json'), JSON.stringify({ host }, null, 2));
}
if (!Object.keys(settings.hooks).length) delete settings.hooks;

fs.mkdirSync(claudeDir, { recursive: true });
fs.writeFileSync(settingsPath, JSON.stringify(settings, null, 2) + '\n');
console.log(uninstall ? 'Hooks removed.' : `Hooks installed. Script: ${destScript}${host ? `, host: ${host}` : ''}`);
console.log('Restart Claude Code sessions / the VS Code window for hooks to take effect.');
