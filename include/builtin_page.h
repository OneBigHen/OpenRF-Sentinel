#pragma once

#include <Arduino.h>

// Built-in configuration page served from flash (PROGMEM) when LittleFS
// does not contain index.html. This provides a first-boot setup GUI that
// works even when the filesystem image has not been uploaded yet.
// Also includes a LittleFS image upload form accessible at /uploadfs.

static const char BUILTIN_CONFIG_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>OpenRF Platform - Setup</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
:root{--background:#0f1117;--surface:#1a1d27;--text:#e0e0e0;--muted:#888;--border:#333;--accent:#4fc3f7;--accent-hover:#29b6f6;--success:#4caf50;--danger:#f44336}
body{font-family:"DM Sans","Plus Jakarta Sans",sans-serif;background:var(--background);color:var(--text);min-height:100vh;display:flex;align-items:center;justify-content:center;padding:24px}
.card{background:var(--surface);border-radius:16px;padding:32px;max-width:440px;width:100%;box-shadow:0 8px 32px rgba(0,0,0,.4)}
h1{font-size:24px;margin-bottom:4px;color:var(--accent)}
.subtitle{font-size:14px;color:var(--muted);margin-bottom:24px}
.field{margin-bottom:16px}
label{display:block;font-size:13px;color:#aaa;margin-bottom:4px;font-weight:600}
input[type="text"],input[type="password"],input[type="number"]{width:100%;padding:12px;border:1px solid var(--border);border-radius:8px;background:var(--background);color:var(--text);font-size:14px;outline:none;transition:border-color .2s}
input:focus{border-color:var(--accent)}
.row{display:flex;gap:12px}
.row .field{flex:1}
button{width:100%;padding:12px;border:none;border-radius:8px;background:var(--accent);color:var(--background);font-size:15px;font-weight:700;cursor:pointer;transition:background .2s;margin-top:8px}
button:hover{background:var(--accent-hover)}
button:disabled{opacity:.5;cursor:wait}
.toggle{display:flex;align-items:center;gap:8px;margin-bottom:16px}
.toggle input{width:18px;height:18px;accent-color:var(--accent)}
.msg{padding:10px 14px;border-radius:8px;font-size:13px;margin-top:12px;display:none}
.msg.ok{background:#1b3a2a;color:var(--success);display:block}
.msg.err{background:#3a1b1b;color:var(--danger);display:block}
.status{font-size:12px;color:#666;margin-top:16px;text-align:center}
a{color:var(--accent);text-decoration:none}
.sep{border:0;border-top:1px solid var(--border);margin:24px 0}
.section-label{font-size:13px;color:var(--muted);margin-bottom:8px}
.upload-button{background:#555;color:#fff}
.compact{margin-top:8px}
small{font-size:11px;color:#666}
</style>
</head>
<body>
<div class="card">
<h1>OpenRF Platform</h1>
<p class="subtitle">First-boot WiFi setup. Configure your network below.</p>

<div class="field">
<label>Hostname</label>
<input type="text" id="hostname" value="openrf-esp32" maxlength="32">
</div>
<div class="field">
<label>WiFi SSID</label>
<input type="text" id="wifi_ssid" placeholder="Your WiFi name" maxlength="32">
</div>
<div class="field">
<label>WiFi Password</label>
<input type="password" id="wifi_password" placeholder="Leave empty for open networks" maxlength="64">
</div>
<div class="toggle">
<input type="checkbox" id="mqtt_enabled">
<label for="mqtt_enabled" style="margin:0">Enable MQTT</label>
</div>
<div class="row">
<div class="field">
<label>MQTT Host</label>
<input type="text" id="mqtt_host" placeholder="192.168.1.146">
</div>
<div class="field">
<label>MQTT Port</label>
<input type="number" id="mqtt_port" value="1883" min="1" max="65535">
</div>
</div>
<div class="row">
<div class="field">
<label>MQTT User (optional)</label>
<input type="text" id="mqtt_user" placeholder="username">
</div>
<div class="field">
<label>MQTT Password</label>
<input type="password" id="mqtt_password" placeholder="optional">
</div>
</div>
<div class="toggle">
<input type="checkbox" id="ha_discovery" checked>
<label for="ha_discovery" style="margin:0">Home Assistant Discovery</label>
</div>
<div class="field">
<label>Replay Count (1-10)</label>
<input type="number" id="replay_count" value="1" min="1" max="10">
</div>

<button id="saveBtn" onclick="saveConfig()">Save &amp; Restart</button>
<div id="msg" class="msg"></div>

<hr class="sep">
<p class="section-label"><b>Upload Web UI</b> (LittleFS image)</p>
<input type="file" id="fsfile" accept=".bin" style="font-size:12px;margin-bottom:8px">
<button id="fsBtn" class="upload-button" onclick="uploadFs()">Upload LittleFS</button>
<div id="fsMsg" class="msg compact"></div>

<hr class="sep">
<p class="section-label"><b>Firmware OTA</b> (upload .bin)</p>
<input type="file" id="otafile" accept=".bin" style="font-size:12px;margin-bottom:8px">
<button id="otaBtn" class="upload-button" onclick="uploadOta()">Upload Firmware</button>
<div id="otaMsg" class="msg compact"></div>

<div class="status" id="status">Loading...</div>
</div>
<script>
async function loadStatus(){
try{
const r=await fetch('/api/status');
const d=await r.json();
document.getElementById('status').textContent=
'Firmware: '+d.version+' | Mode: '+d.wifi_mode+' | IP: '+d.ip+
' | Free heap: '+(d.free_heap/1024).toFixed(0)+'KB';
}catch(e){
document.getElementById('status').textContent='Device reachable but API error';
}
}
loadStatus();

function buildConfig(){
return{
hostname:document.getElementById('hostname').value,
wifi_ssid:document.getElementById('wifi_ssid').value,
wifi_password:document.getElementById('wifi_password').value,
mqtt_enabled:document.getElementById('mqtt_enabled').checked,
mqtt_host:document.getElementById('mqtt_host').value,
mqtt_port:parseInt(document.getElementById('mqtt_port').value)||1883,
mqtt_user:document.getElementById('mqtt_user').value,
mqtt_password:document.getElementById('mqtt_password').value,
home_assistant_discovery:document.getElementById('ha_discovery').checked,
replay_count:parseInt(document.getElementById('replay_count').value)||1
};
}

async function saveConfig(){
const btn=document.getElementById('saveBtn');
const msg=document.getElementById('msg');
btn.disabled=true;btn.textContent='Saving...';
msg.className='msg';
try{
const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(buildConfig())});
const d=await r.json();
if(d.success){
msg.className='msg ok';msg.textContent=d.message+' Reconnecting...';
setTimeout(()=>location.reload(),8000);
}else{
msg.className='msg err';msg.textContent=d.message||'Save failed';
btn.disabled=false;btn.textContent='Save & Restart';
}
}catch(e){
msg.className='msg err';msg.textContent='Network error: '+e.message;
btn.disabled=false;btn.textContent='Save & Restart';
}
}

async function uploadFs(){
const f=document.getElementById('fsfile').files[0];
if(!f){return;}
const btn=document.getElementById('fsBtn');
const msg=document.getElementById('fsMsg');
btn.disabled=true;msg.className='msg';
msg.textContent='Uploading '+f.name+' ('+(f.size/1024).toFixed(0)+'KB)...';
try{
const fd=new FormData();
fd.append('file',f);
const r=await fetch('/api/system/uploadfs',{method:'POST',body:fd});
const t=await r.text();
if(r.ok){
msg.className='msg ok';msg.textContent='Upload OK! '+t+' Restarting...';
}else{
msg.className='msg err';msg.textContent='Upload failed: '+t;
}
}catch(e){
msg.className='msg err';msg.textContent='Error: '+e.message;
}
btn.disabled=false;
}

async function uploadOta(){
const f=document.getElementById('otafile').files[0];
if(!f){return;}
if(!confirm('Upload new firmware? Device will restart.')){return;}
const btn=document.getElementById('otaBtn');
const msg=document.getElementById('otaMsg');
btn.disabled=true;msg.className='msg';
msg.textContent='Uploading '+f.name+' ('+(f.size/1024).toFixed(0)+'KB)...';
try{
const fd=new FormData();
fd.append('file',f);
const r=await fetch('/api/system/ota',{method:'POST',body:fd});
const t=await r.text();
try{const d=JSON.parse(t);msg.textContent=d.message||t;}catch(e){msg.textContent=t;}
if(r.ok){msg.className='msg ok';}else{msg.className='msg err';}
}catch(e){
msg.className='msg err';msg.textContent='Error: '+e.message;
}
btn.disabled=false;
}
</script>
</body>
</html>
)rawliteral";
