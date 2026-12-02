#pragma once
#include <pgmspace.h>

// Single-page config UI, served from flash (no filesystem upload step needed).
static const char WEB_UI[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Agent Traffic Light</title>
<style>
:root{--bg:#111318;--card:#1b1e26;--fg:#e8eaf0;--mute:#8b91a1;--acc:#7c5cff;--line:#2a2e3a}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--fg);font:15px/1.4 system-ui,sans-serif}
main{max-width:640px;margin:0 auto;padding:16px}
h1{font-size:20px;margin:8px 0 16px}
h2{font-size:13px;text-transform:uppercase;letter-spacing:.08em;color:var(--mute);margin:0 0 12px}
section{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:16px;margin-bottom:16px}
label{display:block;margin:10px 0 4px;color:var(--mute);font-size:13px}
input,select,button{font:inherit;color:var(--fg);background:#0e1015;border:1px solid var(--line);border-radius:6px;padding:8px;width:100%}
input[type=checkbox]{width:auto;margin-right:8px}
input[type=color]{padding:2px;height:36px}
input[type=range]{padding:0}
button{background:var(--acc);border:0;cursor:pointer;font-weight:600;margin-top:14px}
button.sec{background:#2a2e3a}
button.danger{background:#a33}
.row{display:grid;grid-template-columns:1fr 1fr;gap:12px}
.row4{display:grid;grid-template-columns:repeat(4,1fr);gap:8px}
.strip{display:flex;gap:3px;flex-wrap:wrap;padding:10px;background:#000;border-radius:6px;min-height:34px}
.px{width:16px;height:16px;border-radius:50%;background:#222}
table{width:100%;border-collapse:collapse;font-size:13px}
td,th{text-align:left;padding:4px 6px;border-bottom:1px solid var(--line)}
.busy{color:#f55}.idle{color:#5d5}.waiting{color:#fb3}
.mute{color:var(--mute);font-size:13px}
#msg{position:fixed;bottom:12px;left:50%;transform:translateX(-50%);background:#000;padding:10px 16px;border-radius:8px;display:none}
</style></head><body><main>
<h1>&#128678; Agent Traffic Light</h1>

<section><h2>Live</h2>
<div class="strip" id="strip"></div>
<p class="mute" id="net"></p>
<table id="sess"></table>
<div class="row">
<button class="sec" onclick="demo()">Add demo agent</button>
<button class="sec" onclick="post('/api/clear')">Clear all</button>
</div></section>

<section><h2>Wi-Fi</h2>
<label>Network</label>
<select id="scanSel" onchange="if(this.value)$('#ssid').value=this.value"><option value="">(scan to list networks)</option></select>
<button class="sec" style="margin-top:6px" onclick="scan()">Scan networks</button>
<label>SSID</label><input id="ssid" autocapitalize="none">
<label>Password <span id="hasPass" class="mute"></span></label><input id="pass" type="password" placeholder="leave blank to keep current">
<label>Hostname (reach me at http://&lt;hostname&gt;.local)</label><input id="hostname">
<button onclick="saveWifi()">Save Wi-Fi &amp; reboot</button></section>

<section><h2>LEDs</h2>
<div class="row">
<div><label>Number of LEDs</label><input id="ledCount" type="number" min="1"></div>
<div><label>Data GPIO pin</label><input id="ledPin" type="number" min="0" max="33"></div>
</div>
<div class="row">
<div><label>Colour order</label><select id="colorOrder"><option>GRB</option><option>RGB</option><option>BRG</option><option>RBG</option><option>GBR</option><option>BGR</option></select></div>
<div><label>Stale after (min, 0=never)</label><input id="staleMinutes" type="number" min="0"></div>
</div>
<label>Max brightness: <span id="bv"></span></label><input id="maxBrightness" type="range" min="1" max="255">
<label>Sub-agent brightness: <span id="sv"></span>%</label><input id="subDim" type="range" min="1" max="100">
<label><input id="reverse" type="checkbox">Reverse direction</label>
<label>Sub-agent timeout (seconds, 10-3600)</label><input id="subTimeoutSec" type="number" min="10" max="3600">
<label><input id="breatheBusy" type="checkbox">Busy breathes</label>
<label><input id="breatheIdle" type="checkbox">Idle breathes</label>
<label><input id="breatheWaiting" type="checkbox">Waiting breathes (instead of blinking)</label>
<label><input id="breatheSub" type="checkbox">Sub-agent breathes</label>
<div class="row4">
<div><label>Busy</label><input id="colBusy" type="color"></div>
<div><label>Idle</label><input id="colIdle" type="color"></div>
<div><label>Waiting</label><input id="colWaiting" type="color"></div>
<div><label>Sub-agent</label><input id="colSub" type="color"></div>
</div>
<button onclick="saveLeds()">Save LED settings</button></section>

<section><h2>Device</h2>
<label>OTA update password <span id="otaDef" class="mute"></span></label><input id="otaPass" type="password" maxlength="32" autocomplete="new-password" placeholder="leave blank to keep current">
<button class="sec" onclick="saveOta()">Save OTA password &amp; reboot</button>
<p class="mute">Used by <code>pio run -e esp32dev-ota -t upload</code> (set the same value in <code>--auth</code> in platformio.ini).</p>
<div class="row"><button class="sec" onclick="post('/api/reboot')">Reboot</button>
<button class="danger" onclick="if(confirm('Erase Wi-Fi and all settings?'))post('/api/reset')">Factory reset</button></div>
<p class="mute">Tip: hold the BOOT button for 5s to factory reset.</p></section>
</main><div id="msg"></div>
<script>
const $=s=>document.querySelector(s);
const toast=t=>{const m=$('#msg');m.textContent=t;m.style.display='block';setTimeout(()=>m.style.display='none',3500)};
async function post(p,b){try{const r=await fetch(p,{method:'POST',body:b?JSON.stringify(b):''});return await r.json()}catch(e){return{ok:true,reboot:true}}}
const F=['ledCount','ledPin','colorOrder','maxBrightness','subDim','staleMinutes','subTimeoutSec','colBusy','colIdle','colWaiting','colSub'];
const B=['reverse','breatheBusy','breatheIdle','breatheWaiting','breatheSub'];
async function load(){
 const c=await (await fetch('/api/config')).json();
 $('#ssid').value=c.ssid;$('#hostname').value=c.hostname;$('#hasPass').textContent=c.hasPass?'(saved)':'';
 $('#otaDef').textContent=c.otaPassDefault?'(still the default "agentlight" - please change it)':'(custom, saved)';
 $('#ledCount').max=c.maxLeds;
 F.forEach(k=>$('#'+k).value=c[k]);B.forEach(k=>$('#'+k).checked=c[k]);
 ranges();
}
function ranges(){$('#bv').textContent=$('#maxBrightness').value;$('#sv').textContent=$('#subDim').value}
['maxBrightness','subDim'].forEach(k=>$('#'+k).oninput=ranges);
async function saveLeds(){
 const b={};
 F.forEach(k=>{const e=$('#'+k);b[k]=(e.type==='number'||e.type==='range')?+e.value:e.value});
 B.forEach(k=>b[k]=$('#'+k).checked);
 const r=await post('/api/config',b);
 toast(r.ok?'Saved':(r.error||'Error'));
}
async function saveWifi(){
 const r=await post('/api/config',{ssid:$('#ssid').value,pass:$('#pass').value,hostname:$('#hostname').value});
 if(!r.ok)return toast(r.error||'Error');
 toast(r.reboot?'Rebooting... join your Wi-Fi and open http://'+$('#hostname').value+'.local':'No Wi-Fi changes');
}
async function saveOta(){
 const p=$('#otaPass').value;
 if(!p)return toast('Enter a new OTA password');
 const r=await post('/api/config',{otaPass:p});
 if(!r.ok)return toast(r.error||'Error');
 $('#otaPass').value='';
 toast(r.reboot?'Saved, rebooting...':'Unchanged');
}
async function scan(){
 toast('Scanning...');
 let r=await fetch('/api/scan');
 for(let i=0;r.status===202&&i<20;i++){await new Promise(z=>setTimeout(z,750));r=await fetch('/api/scan')}
 const l=await r.json();
 const s=$('#scanSel');s.innerHTML='<option value="">Select a network</option>';
 l.sort((a,b)=>b.rssi-a.rssi).forEach(n=>{const o=document.createElement('option');o.value=n.ssid;o.textContent=n.ssid+' ('+n.rssi+' dBm)'+(n.open?'':' \u{1F512}');s.appendChild(o)});
}
let demoN=0;
function demo(){
 const id='demo-'+(++demoN);
 post('/api/event',{session_id:id,hook_event_name:'SessionStart'});
 setTimeout(()=>post('/api/event',{session_id:id,hook_event_name:'UserPromptSubmit'}),300);
 setTimeout(()=>post('/api/event',{session_id:id,hook_event_name:'SubagentStart',agent_id:id+'a'}),800);
 setTimeout(()=>post('/api/event',{session_id:id,hook_event_name:'SubagentStart',agent_id:id+'b'}),1200);
}
async function poll(){
 try{
  const s=await (await fetch('/api/state')).json();
  $('#strip').innerHTML=s.pixels.map(c=>'<div class="px" style="background:'+(c==='#000000'?'#222':c)+'"></div>').join('');
  $('#net').textContent=s.wifi.mode+' · '+s.wifi.ip+(s.wifi.mode==='station'?' · '+s.wifi.rssi+' dBm':' · AP '+s.wifi.ap)+' · up '+s.uptime+'s';
  $('#sess').innerHTML=s.sessions.length?'<tr><th>Session</th><th>State</th><th>Sub-agents</th><th>Last seen</th></tr>'+s.sessions.map(x=>'<tr><td>'+x.id+'</td><td class="'+x.state+'">'+x.state+'</td><td>'+x.subs+'</td><td>'+x.age+'s</td></tr>').join(''):'<tr><td class="mute">No agents reporting yet</td></tr>';
 }catch(e){}
 setTimeout(poll,1500);
}
load();poll();
</script></body></html>)HTML";
