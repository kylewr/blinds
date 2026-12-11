#pragma once

#include <Arduino.h>

const char OTA_UI[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Blinds firmware update</title><style>
:root{color-scheme:dark}*{box-sizing:border-box}body{background:#090d13;color:#edf5ff;font:16px/1.5 system-ui;margin:0}main{max-width:650px;margin:40px auto;padding:24px}a{color:#39d6ff}label{display:block;margin-top:22px}input,button{font:inherit;border:1px solid #40546c;border-radius:8px;padding:11px;background:#121a25;color:inherit}input{display:block;width:100%;margin-top:7px}button{cursor:pointer;margin:20px 8px 10px 0}button:disabled{opacity:.4;cursor:default}#install{background:#0b3c4e}progress{width:100%;height:22px}#status{white-space:pre-wrap;min-height:3em}small{color:#91a5bd}pre{white-space:pre-wrap;padding:16px;background:#121a25;border-radius:8px}
</style></head><body><main><a href="/">← Test bench</a><h1>Firmware update</h1>
<p>Updating stops the stepper and detaches the servo. Both stay off after an error or reboot.</p>
<small>Use a trusted LAN. The password and upload travel over HTTP. Compatibility and image integrity are checked; firmware signatures are not required.</small>
<label for="password">OTA password</label><input id="password" type="password" autocomplete="off" placeholder="Configured with the OTA_PASSWORD build flag">
<button id="check" type="button">Check controller</button><pre id="current">Current build: not checked</pre>
<label for="firmware">Application firmware.bin</label><input id="firmware" type="file" accept=".bin"><pre id="candidate">Select the application binary from .pio/build/esp32-c3-web/.</pre>
<button id="install" type="button" disabled>Stop outputs &amp; install</button><button id="cancel" type="button" disabled>Cancel update</button>
<progress id="progress" max="100" value="0"></progress><p id="status" role="status" aria-live="polite"></p>
<script>
(()=>{'use strict';
const $=id=>document.getElementById(id),sleep=ms=>new Promise(r=>setTimeout(r,ms));
let file=null,current=null,token='',xhr=null,running=false,cancelled=false,candidate=null,selection=0;
function say(message){$('status').textContent=message}
function controls(){ $('install').disabled=running||!file||!current||!candidate||!!current?.locked||!!current?.bootPending;$('cancel').disabled=!running||!token;$('check').disabled=running;$('firmware').disabled=running;$('password').disabled=running }
function headers(){return{'Authorization':'Basic '+btoa(String.fromCharCode(...new TextEncoder().encode('admin:'+$('password').value))),'X-Blinds-OTA':'1'}}
async function api(path,method='GET',extra={}){
  const response=await fetch('/api/ota/'+path,{method,headers:{...headers(),...extra},cache:'no-store',credentials:'omit'});
  const data=await response.json();if(!response.ok)throw Error(data.error||'Request failed');return data;
}
function text(bytes,start,len){const data=bytes.slice(start,start+len),end=data.indexOf(0);if(end<1)throw Error('Malformed firmware metadata');for(const c of data.slice(0,end))if(c<32||c>126)throw Error('Malformed firmware metadata');return String.fromCharCode(...data.slice(0,end))}
async function inspect(selected){
  const bytes=new Uint8Array(await selected.slice(0,416).arrayBuffer());
  if(bytes.length<416||bytes[0]!==233||bytes[12]!==5||bytes[13]!==0||bytes[23]!==1)throw Error('Select an ESP32-C3 application firmware.bin with an image digest');
  const view=new DataView(bytes.buffer);
  if(view.getUint32(32,true)!==0xabcd5432)throw Error('Factory and bootloader images cannot be uploaded');
  if(String.fromCharCode(...bytes.slice(288,296))!=='BLNDOTA1'||view.getUint32(296,true)!==1)throw Error('Missing or unsupported blinds OTA metadata');
  const m={product:text(bytes,300,16),target:text(bytes,316,12),hardware:text(bytes,328,24),version:text(bytes,352,24),build:text(bytes,392,16),imageId:Array.from(bytes.slice(176,208),c=>c.toString(16).padStart(2,'0')).join('')};
  if(m.product!=='blinds-web'||m.target!=='esp32c3')throw Error('Firmware is for a different product or target');
  return m;
}
$('firmware').onchange=async()=>{const id=++selection,selected=$('firmware').files[0];file=null;candidate=null;controls();if(!selected)return;
  try{const metadata=await inspect(selected);if(id!==selection)return;file=selected;candidate=metadata;$('candidate').textContent=`New build: ${metadata.version} (${metadata.build})\n${metadata.target} · ${metadata.hardware}\n${selected.size.toLocaleString()} bytes`;say('Firmware metadata found. The controller will verify compatibility and the complete image.')}catch(error){if(id===selection){$('candidate').textContent='Cannot install this file';say(error.message)}}controls();};
$('check').onclick=async()=>{current=null;controls();try{current=await api('status');$('current').textContent=`Current build: ${current.version} (${current.build})\n${current.hardware}\nOTA capacity: ${current.maxSize.toLocaleString()} bytes`;say(current.bootPending?'New firmware is completing its startup check. Try again shortly.':current.locked?'An update is already active.': 'Controller ready.')}catch(error){say(error.message)}controls();};
function upload(){return new Promise((resolve,reject)=>{xhr=new XMLHttpRequest();xhr.open('POST','/api/ota/upload');for(const [key,value] of Object.entries({...headers(),'X-OTA-Token':token,'Content-Type':'application/octet-stream'}))xhr.setRequestHeader(key,value);xhr.timeout=180000;xhr.upload.onprogress=event=>{if(event.lengthComputable){$('progress').value=event.loaded/event.total*100;say(event.loaded===event.total?'Upload sent. Verifying firmware…':`Uploading ${Math.round(event.loaded/event.total*100)}%`)}};xhr.onload=()=>{try{const data=JSON.parse(xhr.responseText);if(xhr.status!==200)throw Error(data.error||'Update failed');resolve()}catch(error){reject(error)}};xhr.onerror=()=>reject(Error('Connection lost. Check the controller before retrying.'));xhr.ontimeout=()=>reject(Error('Upload timed out'));xhr.onabort=()=>reject(Error('Update cancelled'));xhr.send(file)})}
$('install').onclick=async()=>{if(running||!file||!candidate||!current)return;running=true;cancelled=false;controls();$('progress').value=0;
  try{if(file.size>current.maxSize)throw Error('Firmware is too large for the OTA slot');say('Stopping outputs…');const session=await api('start','POST',{'X-Firmware-Size':String(file.size)});token=session.token;controls();
    for(let attempt=0;;attempt++){if(cancelled)throw Error('Update cancelled');const state=await api('status');if(state.state==='ready')break;if(state.state==='failed'||attempt>=100)throw Error(state.error||'Controller did not become ready');await sleep(100)}
    if(cancelled)throw Error('Update cancelled');await upload();token='';say('Firmware verified. Rebooting… Both outputs will remain off.');$('progress').value=100;
    await sleep(4000);for(let attempt=0;attempt<45;attempt++){try{const state=await api('status');if(!state.bootPending){say(state.imageId===candidate.imageId?`Running ${state.version} (${state.build}). Startup check complete.`:`Controller is running a different image: ${state.version} (${state.build}). The update may have rolled back.`);return}}catch{}await sleep(1500)}say('Update accepted. Reconnect to check startup or recovery status.');
  }catch(error){say(error.message);if(token){try{await api('cancel','POST',{'X-OTA-Token':token})}catch{}}}
  finally{token='';xhr=null;running=false;controls()}
};
$('cancel').onclick=async()=>{cancelled=true;if(xhr)xhr.abort();if(token){try{await api('cancel','POST',{'X-OTA-Token':token});say('Update cancelled. Both outputs remain off.')}catch(error){say(error.message)}}};
})();
</script></main></body></html>)HTML";
