#!/usr/bin/env node
// Plays a fake multi-agent scenario at the light so you can test without Claude.
// Usage: node tools/simulate.js [host]     (default agentlight.local)
const host = process.argv[2] || process.env.AGENT_LIGHT_HOST || 'agentlight.local';
const send = (session_id, hook_event_name, agent_id) =>
  fetch(`http://${host}/api/event`, {
    method: 'POST',
    body: JSON.stringify({ session_id, hook_event_name, agent_id }),
  }).then(r => r.json()).then(() => console.log(session_id, hook_event_name, agent_id || ''));
const sleep = ms => new Promise(r => setTimeout(r, ms));

(async () => {
  for (const s of ['A', 'B', 'C']) await send(s, 'SessionStart');      // 3 idle: green green green
  await sleep(1500);
  await send('A', 'UserPromptSubmit');                                  // A busy
  await sleep(1500);
  await send('A', 'SubagentStart', 'a1');                               // A + 1 purple
  await send('A', 'SubagentStart', 'a2');                               // A + 2 purple
  await sleep(2000);
  await send('B', 'UserPromptSubmit');
  await send('C', 'Notification');                                      // C waiting (amber)
  await sleep(3000);
  await send('A', 'SubagentStop', 'a1');
  await sleep(1500);
  await send('A', 'Stop');
  await send('B', 'Stop');
  await send('C', 'UserPromptSubmit');
  await sleep(2000);
  for (const s of ['A', 'B', 'C']) await send(s, 'SessionEnd');
})().catch(e => { console.error('failed:', e.message); process.exit(1); });
