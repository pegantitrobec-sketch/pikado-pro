#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>

// ==========================================
// 1. NASTAVITVE PIKADO PRO (ULTRA-NIZKA LATENCA)
// ==========================================
const char* DEVICE_ID = "TARA_01";
const char* AP_SSID   = "Pikado";
const char* AP_PASS   = "12345678";

// Brez poševnice na koncu — mora biti enak kot FIREBASE_DB v index.html
const char* FIREBASE_BASE_URL = "https://pikado-pro-default-rtdb.europe-west1.firebasedatabase.app";

// Privzeti Wi-Fi (če v Preferences še ni shranjenega)
const char* DEFAULT_SSID = "Tine";
const char* DEFAULT_PASS = "25995260";

// Prag občutljivosti za hitre puščice (ob šumu dvigni na 8-12)
const int CHANGE_THRESHOLD = 6;

// Double 1 (1-18) za 3x zaporedni preklop med Wi-Fi (Oblak) in Local (AP)
const int D1_PIN_A = 1;
const int D1_PIN_B = 18;

// Čas med dvema zadetkoma (ms)
const unsigned long HIT_DEBOUNCE_MS = 400;

// Diagnostika (pusti 0, ker je index 19 = GPIO 1 = TX0!)
#define DEBUG_SERIAL 0
#define USE_INPUT_PULLUP 0
// ==========================================

const int pins[20] = {
  13, 14, 27, 26, 25, 33, 32, 35, 34, 39, 36, 23, // Zgornji konektor (0..11)
  22, 21, 19, 18, 5, 4, 15, 1                     // Spodnji konektor (12..19, zadnji = TX0)
};
const int LED_PIN = 2;

Preferences prefs;
WebServer webServer(80);
WebSocketsServer localWs(81);
WiFiClientSecure tlsClient;

bool localMode = false;
bool wsRunning = false;
bool routesRegistered = false;
bool tlsWarm = false;

String savedSsid = "";
String savedPass = "";
String lastHitStr = "";
unsigned long lastHitTs = 0;
uint32_t hitCounter = 0;

int baselineLow[20] = {0};
unsigned long lastHitTime = 0;
unsigned long lastWifiRetry = 0;
unsigned long ledOffAt = 0;

int d1ClickCount = 0;
unsigned long lastD1ClickTime = 0;

// ==========================================
// 100% OFFLINE LOCAL STRAN + WI-FI PORTAL (http://192.168.4.1/)
// ==========================================
const char LOCAL_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="sl">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Pikado Pro Local</title>
<style>
*{box-sizing:border-box}
body{font-family:system-ui,-apple-system,sans-serif;text-align:center;background:#0b0e14;color:#f2f5fa;padding:12px;margin:0}
h1{font-size:21px;margin:6px 0 10px}
h2{margin:0 0 8px;font-size:14px;color:#00e5ff;text-transform:uppercase;letter-spacing:.6px}
.box{background:#141923;padding:14px;border-radius:14px;max-width:520px;margin:10px auto;border:1px solid #2a3345}
button,label.btn,a.btn{display:inline-flex;align-items:center;justify-content:center;gap:6px;font-size:14px;padding:12px 14px;border-radius:11px;border:none;background:#00e676;color:#05070a;font-weight:700;cursor:pointer;margin:4px 0;width:100%;text-decoration:none}
button:disabled{background:#262e3d;color:#67748b}
#startBtn.active{background:#1c2331;color:#fff;border:1px solid #00e676}
#recBtn{background:#ff5252;color:#fff}
#recBtn.recording{background:#ff9100;color:#000}
input[type=file]{display:none}
input[type=text],input[type=password],select{padding:10px;border-radius:10px;border:1px solid #2a3345;background:#0f141e;color:#fff;font-size:14px;margin:4px 0;width:100%}
.row{display:flex;gap:6px;align-items:center;justify-content:center;flex-wrap:wrap}
#hitBig{font-size:42px;font-weight:900;color:#fff;margin:2px 0}
#log{font-size:14px;color:#ffd600;margin:6px 0;font-weight:700}
.f-row{display:flex;justify-content:space-between;align-items:center;background:#1c2331;padding:8px 10px;border-radius:9px;margin:5px 0}
.f-row label{display:flex;align-items:center;gap:8px;font-weight:700;font-size:14px}
.f-row input[type=checkbox]{width:18px;height:18px;accent-color:#00e676}
.sm{width:auto;padding:7px 11px;font-size:12px;border-radius:9px;background:#1c2331;color:#fff;border:1px solid #2a3345}
#fileList{font-size:13px;color:#ccc;text-align:left;max-height:200px;overflow-y:auto;margin-top:8px}
#fileList li{display:flex;justify-content:space-between;align-items:center;padding:6px 4px;border-bottom:1px solid #222a3a}
.hint{font-size:11px;color:#8b98ae;margin-top:6px;line-height:1.35}
</style>
</head>
<body>
<h1>🎯 Pikado Pro Local</h1>

<div class="box">
  <div id="hitBig">—</div>
  <div id="log">Povezujem na tarčo...</div>
  <button id="startBtn" onclick="enableAudio()">🔊 VKLOP ZVOKA</button>
</div>

<div class="box">
  <h2>📶 Poveži tarčo na Wi-Fi (Oblak)</h2>
  <form action="/save-wifi" method="POST">
    <div class="row"><button type="button" class="sm" onclick="scanWifi()">🔄 Poišči omrežja</button><button type="button" class="sm" onclick="recal()">⚖️ Kalibriraj tarčo</button></div>
    <select id="wifiScan" onchange="if(this.value)document.getElementById('ssid').value=this.value"><option value="">-- Klikni Poišči omrežja --</option></select>
    <input id="ssid" name="ssid" type="text" placeholder="Ime Wi-Fi (SSID)" required>
    <input name="pass" type="password" placeholder="Geslo (pusti prazno za shranjeno)">
    <button type="submit">Shrani in poveži na Wi-Fi</button>
  </form>
  <div class="row">
    <button class="sm" onclick="document.getElementById('ssid').value='Tine'">Tine</button>
    <button class="sm" onclick="document.getElementById('ssid').value='TTG'">TTG</button>
    <button class="sm" style="background:#448aff;border:none" onclick="tryCloud()">☁️ Nazaj v Oblak</button>
  </div>
  <div class="hint" id="statusLine">3× Double 1 (1-18) preklopi med Local in Wi-Fi.</div>
</div>

<div class="box">
  <h2>📁 Mape (Random Mix)</h2>
  <div id="folders"></div>
  <div class="row"><input type="text" id="newF" placeholder="Ime nove mape" style="flex:1;width:auto"><button class="sm" style="background:#00e676;color:#000;border:none;padding:10px 14px" onclick="addF()">+ Dodaj</button></div>
</div>

<div class="box">
  <h2>🎙️ Snemanje &amp; Posnetki</h2>
  <select id="recF" onchange="renderList()"></select>
  <input type="text" id="keyIn" placeholder="Koda polja (npr. 1-18)">
  <button id="recBtn" onclick="toggleRec()">🎙️ POSNEMI ZVOK</button>
  <div class="row" style="margin-top:6px">
    <button class="sm" style="background:#448aff;border:none" onclick="expZip()">⬇️ ZIP</button>
    <label class="btn sm" style="background:#7c4dff;border:none;margin:0">⬆️ ZIP<input type="file" accept=".zip" onchange="impZip(this.files[0]);this.value=''"></label>
    <label class="btn sm" style="margin:0">📂 MP3/WAV<input type="file" accept="audio/*" multiple onchange="impFiles(this.files);this.value=''"></label>
    <a class="btn sm" style="background:#0f9d58;border:none;margin:0" href="https://drive.google.com/drive/my-drive" target="_blank" rel="noopener">☁️ Drive</a>
  </div>
  <div id="fileList"></div>
  <div class="hint">Brisanje je odklenjeno samo v obkljukani mapi. Za snemanje brez opozoril odpri https://pegantitrobec-sketch.github.io/pikado-pro/</div>
</div>

<script>
const DB="PikadoLocalV2",ST="audio_entries";
let dbMap={"Privzeta":{}},act=new Set(["Privzeta"]),ctx=null,audioOn=false,cur=null,ws=null,wsT=null;
let rec=null,chunks=[],isRec=false,rKey=null,rF=null,lastK=null;
const $=id=>document.getElementById(id),log=t=>$("log").textContent=t;
const extOf=n=>{const m=/\.([a-zA-Z0-9]+)$/.exec(n||"");return m?m[1].toLowerCase():"webm"};
const gExt=m=>(m||"").includes("mp4")?"m4a":(m||"").includes("mp3")||(m||"").includes("mpeg")?"mp3":(m||"").includes("wav")?"wav":(m||"").includes("ogg")?"ogg":"webm";
const gMime=n=>n.endsWith(".mp3")?"audio/mpeg":n.endsWith(".wav")?"audio/wav":n.endsWith(".ogg")?"audio/ogg":n.endsWith(".m4a")||n.endsWith(".mp4")?"audio/mp4":"audio/webm";

async function loadStatus(){try{const d=await (await fetch("/status")).json();if(d.ssid)$("ssid").value=d.ssid;$("statusLine").textContent=`ID: ${d.deviceId} | Wi-Fi: ${d.ssid||"-"} | Prag: ${d.threshold} | Zadetkov: ${d.hits}`}catch(_){}}
async function scanWifi(){const s=$("wifiScan");s.innerHTML="<option>Iščem...</option>";try{const l=await (await fetch("/scan")).json();s.innerHTML='<option value="">-- Izberi omrežje --</option>';for(const n of l){const o=document.createElement("option");o.value=n.ssid;o.textContent=`${n.ssid} (${n.rssi} dBm)`;s.appendChild(o)}}catch(_){s.innerHTML="<option>Napaka</option>"}}
async function recal(){try{await fetch("/recal",{method:"POST"});log("⚖️ Tarča ponovno kalibrirana")}catch(_){}}
async function tryCloud(){if(!confirm("Preklopim nazaj na Wi-Fi (Oblak)?"))return;try{await fetch("/wifi-mode",{method:"POST"});log("Preklapljam na Wi-Fi...")}catch(_){}}

function ensureCtx(){const AC=window.AudioContext||window.webkitAudioContext;if(!AC)return null;if(!ctx)ctx=new AC();if(ctx.state==="suspended")ctx.resume().catch(()=>{});return ctx}
function enableAudio(){audioOn=true;ensureCtx();$("startBtn").classList.add("active");$("startBtn").textContent="✅ ZVOK AKTIVEN";decodeAll();log("Zvok vklopljen!")}
async function dec(e){if(!ctx||!e||e.buf||e.no)return;try{e.buf=await ctx.decodeAudioData((await e.blob.arrayBuffer()).slice(0))}catch(_){e.no=true}}
function decodeAll(){for(const f of Object.keys(dbMap))for(const k of Object.keys(dbMap[f]))dec(dbMap[f][k])}
function playE(e){if(cur){try{cur.stop?cur.stop(0):cur.pause()}catch(_){}}const c=ensureCtx();if(c&&e.buf){try{const s=c.createBufferSource();s.buffer=e.buf;s.connect(c.destination);cur=s;s.start(0);return}catch(_){}}dec(e);const a=new Audio(e.url);cur=a;a.play().catch(()=>{})}

function openDB(){return new Promise((res,rej)=>{if(!indexedDB)return rej();const r=indexedDB.open(DB,1);r.onupgradeneeded=e=>e.target.result.createObjectStore(ST);r.onsuccess=()=>res(r.result);r.onerror=()=>rej(r.error)})}
async function putDB(f,k,b,ext){const d=await openDB();return new Promise((res,rej)=>{const t=d.transaction(ST,"readwrite");t.objectStore(ST).put({f,k,b,ext},f+"::"+k);t.oncomplete=res;t.onerror=()=>rej(t.error)})}
async function delDB(f,k){const d=await openDB();return new Promise((res,rej)=>{const t=d.transaction(ST,"readwrite");t.objectStore(ST).delete(f+"::"+k);t.oncomplete=res;t.onerror=()=>rej(t.error)})}
async function loadDB(){try{const d=await openDB();await new Promise(res=>{const r=d.transaction(ST,"readonly").objectStore(ST).getAll();r.onsuccess=()=>{for(const x of(r.result||[])){if(!dbMap[x.f])dbMap[x.f]={};dbMap[x.f][x.k]={url:URL.createObjectURL(x.b),blob:x.b,ext:x.ext||"webm"}}res()};r.onerror=res})}catch(_){}renderUI()}

function renderUI(){
  const bx=$("folders"),sl=$("recF"),pv=sl.value;bx.innerHTML="";sl.innerHTML="";
  for(const f of Object.keys(dbMap)){
    const row=document.createElement("div");row.className="f-row";
    const lb=document.createElement("label"),cb=document.createElement("input");cb.type="checkbox";cb.checked=act.has(f);
    cb.onchange=()=>{cb.checked?act.add(f):act.delete(f);renderList()};
    const sp=document.createElement("span");sp.textContent=`${f} (${Object.keys(dbMap[f]).length})`;
    lb.appendChild(cb);lb.appendChild(sp);row.appendChild(lb);
    if(f!=="Privzeta"){const b=document.createElement("button");b.className="sm";b.style.color="#ff5252";b.textContent="🗑️";b.onclick=async()=>{if(!confirm("Izbrišem mapo?"))return;for(const k of Object.keys(dbMap[f]))await delDB(f,k);delete dbMap[f];act.delete(f);renderUI()};row.appendChild(b)}
    bx.appendChild(row);
    const o=document.createElement("option");o.value=f;o.textContent=f;sl.appendChild(o);
  }
  if(pv&&dbMap[pv])sl.value=pv;renderList();
}
function addF(){const n=$("newF").value.trim().replace(/[^a-zA-Z0-9čšžČŠŽ _-]/g,"");if(!n)return;if(!dbMap[n])dbMap[n]={};act.add(n);$("newF").value="";renderUI();$("recF").value=n;renderList()}
function renderList(){
  const f=$("recF").value||"Privzeta",ul=act.has(f),keys=Object.keys(dbMap[f]||{}).sort(),d=$("fileList");d.innerHTML="";
  if(!keys.length){d.textContent=`V mapi '${f}' ni posnetkov.`;return}
  const u=document.createElement("ul");u.style="list-style:none;padding:0;margin:4px 0";
  for(const k of keys){
    const li=document.createElement("li"),nm=document.createElement("span");nm.textContent=k;li.appendChild(nm);
    const r=document.createElement("div");r.className="row";
    const p=document.createElement("button");p.className="sm";p.style.color="#00e676";p.textContent="▶️";p.onclick=()=>playE(dbMap[f][k]);r.appendChild(p);
    if(ul){const dl=document.createElement("button");dl.className="sm";dl.style.color="#ff5252";dl.textContent="🗑️";dl.onclick=async()=>{delete dbMap[f][k];await delDB(f,k);renderUI()};r.appendChild(dl)}
    else{const lk=document.createElement("span");lk.textContent="🔒";r.appendChild(lk)}
    li.appendChild(r);u.appendChild(li);
  }
  d.appendChild(u);
}

const crcT=new Uint32Array(256);for(let i=0;i<256;i++){let c=i;for(let j=0;j<8;j++)c=(c&1)?(0xEDB88320^(c>>>1)):(c>>>1);crcT[i]=c>>>0}
const crc32=b=>{let c=0xFFFFFFFF;for(let i=0;i<b.length;i++)c=crcT[(c^b[i])&255]^(c>>>8);return(c^0xFFFFFFFF)>>>0};
async function expZip(){
  const sel=Array.from(act).filter(f=>dbMap[f]&&Object.keys(dbMap[f]).length);if(!sel.length)return alert("Obkljukaj vsaj eno mapo s posnetki.");
  const enc=new TextEncoder(),parts=[],cd=[];let off=0;
  for(const f of sel)for(const k of Object.keys(dbMap[f])){
    const e=dbMap[f][k],nm=sel.length>1?`${f}/${k}.${e.ext}`:`${k}.${e.ext}`,nb=enc.encode(nm),dt=new Uint8Array(await e.blob.arrayBuffer()),cr=crc32(dt);
    const lh=new ArrayBuffer(30+nb.length),lv=new DataView(lh);lv.setUint32(0,0x04034b50,true);lv.setUint16(4,20,true);lv.setUint16(6,0x0800,true);lv.setUint32(14,cr,true);lv.setUint32(18,dt.length,true);lv.setUint32(22,dt.length,true);lv.setUint16(26,nb.length,true);new Uint8Array(lh).set(nb,30);parts.push(lh,dt);
    const ch=new ArrayBuffer(46+nb.length),cv=new DataView(ch);cv.setUint32(0,0x02014b50,true);cv.setUint16(4,20,true);cv.setUint16(6,20,true);cv.setUint16(8,0x0800,true);cv.setUint32(16,cr,true);cv.setUint32(20,dt.length,true);cv.setUint32(24,dt.length,true);cv.setUint16(28,nb.length,true);cv.setUint32(42,off,true);new Uint8Array(ch).set(nb,46);cd.push(ch);off+=lh.byteLength+dt.length;
  }
  const cs=cd.reduce((s,b)=>s+b.byteLength,0),eo=new ArrayBuffer(22),ev=new DataView(eo);ev.setUint32(0,0x06054b50,true);ev.setUint16(8,cd.length,true);ev.setUint16(10,cd.length,true);ev.setUint32(12,cs,true);ev.setUint32(16,off,true);
  const a=document.createElement("a");a.href=URL.createObjectURL(new Blob([...parts,...cd,eo],{type:"application/zip"}));a.download=sel.length===1?`${sel[0]}.zip`:"Pikado_Mape.zip";a.click();log("💾 ZIP izvožen");
}
async function impZip(file){
  if(!file)return;const fb=file.name.replace(/\.zip$/i,"").trim()||"Uvoženo",buf=new Uint8Array(await file.arrayBuffer()),dv=new DataView(buf.buffer,buf.byteOffset,buf.byteLength),dc=new TextDecoder("utf-8");let p=0,cnt=0;
  while(p+30<=buf.length&&dv.getUint32(p,true)===0x04034b50){
    const cm=dv.getUint16(p+8,true),cs=dv.getUint32(p+18,true),nl=dv.getUint16(p+26,true),el=dv.getUint16(p+28,true),nm=dc.decode(buf.subarray(p+30,p+30+nl)),ds=p+30+nl+el,raw=buf.subarray(ds,ds+cs);p=ds+cs;
    if(nm.endsWith("/")||!/\.(mp3|wav|webm|ogg|m4a|mp4)$/i.test(nm))continue;
    const bytes=cm===0?raw:(cm===8&&typeof DecompressionStream!=="undefined"?new Uint8Array(await new Response(new Blob([raw]).stream().pipeThrough(new DecompressionStream("deflate-raw"))).arrayBuffer()):null);if(!bytes)continue;
    const pts=nm.replace(/\\/g,"/").split("/").filter(Boolean),fn=pts.pop(),f=pts.length?pts[pts.length-1]:fb,k=fn.replace(/\.[^/.]+$/,"").trim(),ext=extOf(fn),bl=new Blob([bytes],{type:gMime(fn)});
    if(!dbMap[f])dbMap[f]={};act.add(f);dbMap[f][k]={url:URL.createObjectURL(bl),blob:bl,ext};await putDB(f,k,bl,ext);cnt++;
  }
  renderUI();decodeAll();log(`✅ Uvoženih ${cnt} zvokov`);
}
async function impFiles(fs){const f=$("recF").value||"Privzeta";if(!dbMap[f])dbMap[f]={};for(const x of fs){const k=x.name.replace(/\.[^/.]+$/,"").trim(),ext=extOf(x.name);dbMap[f][k]={url:URL.createObjectURL(x),blob:x,ext};await putDB(f,k,x,ext)}renderUI();decodeAll();log(`✅ Uvoženih ${fs.length} datotek`)}

function playHit(k){lastK=k;$("hitBig").textContent=k;if(!isRec)$("keyIn").value=k;if(isRec)return;const pool=[];for(const f of act)if(dbMap[f]?.[k])pool.push({f,e:dbMap[f][k]});if(pool.length){const c=pool[Math.floor(Math.random()*pool.length)];log(`🎯 ${k} [${c.f}]`);if(audioOn)playE(c.e)}else log(`🎯 ${k} (brez zvoka)`)}
async function toggleRec(){
  const b=$("recBtn");
  if(isRec){isRec=false;rec.stop();return}
  const k=$("keyIn").value.trim()||lastK;if(!k)return alert("Zadeni tarčo ali vpiši kodo polja.");
  try{
    const st=await navigator.mediaDevices.getUserMedia({audio:true});rKey=k;rF=$("recF").value||"Privzeta";chunks=[];
    rec=new MediaRecorder(st);rec.ondataavailable=e=>{if(e.data.size>0)chunks.push(e.data)};
    rec.onstop=async()=>{st.getTracks().forEach(t=>t.stop());const mt=rec.mimeType||"audio/webm",ext=gExt(mt),bl=new Blob(chunks,{type:mt});if(!dbMap[rF])dbMap[rF]={};const e={url:URL.createObjectURL(bl),blob:bl,ext};dbMap[rF][rKey]=e;await putDB(rF,rKey,bl,ext);dec(e);renderUI();b.classList.remove("recording");b.textContent="🎙️ POSNEMI ZVOK";log(`💾 Shranjeno: ${rKey}`)};
    rec.start();isRec=true;b.classList.add("recording");b.textContent="⏹️ USTAVI";log("🔴 Snemam...");
  }catch(e){alert("Brskalnik je blokiral mikrofon. Na http://192.168.4.1 vklopi chrome://flags/#unsafely-treat-insecure-origin-as-secure")}
}
function connectWS(){if(wsT){clearTimeout(wsT);wsT=null}if(ws){ws.onclose=null;ws.close()}ws=new WebSocket("ws://"+location.hostname+":81/");ws.onopen=()=>log("✅ Local povezan (<5 ms)!");ws.onmessage=e=>playHit(String(e.data||"").trim());ws.onclose=()=>{log("Obnavljam povezavo...");wsT=setTimeout(connectWS,1200)}}
loadDB();loadStatus();connectWS();
document.addEventListener("pointerdown",()=>{if(!audioOn)enableAudio()},{once:true,passive:true});
</script>
</body>
</html>
)rawliteral";

// ==========================================
// POMOŽNE FUNKCIJE
// ==========================================
String jsonEscape(const String& s) {
  String out;
  out.reserve(s.length() + 4);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '\\' || c == '"') { out += '\\'; out += c; }
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if ((uint8_t)c >= 0x20) out += c;
  }
  return out;
}

void blinkLed(int times, int ms = 160) {
  for (int i = 0; i < times; i++) {
    digitalWrite(LED_PIN, HIGH);
    delay(ms);
    digitalWrite(LED_PIN, LOW);
    delay(ms);
  }
}

void pulseLedNonBlocking(unsigned long ms = 35) {
  digitalWrite(LED_PIN, HIGH);
  ledOffAt = millis() + ms;
}

void sampleMatrix(int counts[20]) {
  for (int i = 0; i < 20; i++) counts[i] = 0;
  for (int s = 0; s < 16; s++) {
    for (int i = 0; i < 20; i++) {
      if (digitalRead(pins[i]) == LOW) counts[i]++;
    }
    delayMicroseconds(80);
  }
}

void calibrateMatrix() {
  for (int i = 0; i < 20; i++) baselineLow[i] = 0;
  int temp[20];
  for (int k = 0; k < 10; k++) {
    sampleMatrix(temp);
    for (int i = 0; i < 20; i++) baselineLow[i] += temp[i];
  }
  for (int i = 0; i < 20; i++) baselineLow[i] /= 10;

#if DEBUG_SERIAL
  Serial.print("Baseline: ");
  for (int i = 0; i < 20; i++) {
    Serial.print(baselineLow[i]);
    if (i < 19) Serial.print(",");
  }
  Serial.println();
#endif
}

// ==========================================
// OGREVANJE TLS SEJE (da je že 1. zadetek hiter!)
// ==========================================
void warmUpFirebase() {
  if (WiFi.status() != WL_CONNECTED) return;
  tlsClient.setInsecure();
  String url = String(FIREBASE_BASE_URL) + "/pikado/" + String(DEVICE_ID) + "/ts.json";
  HTTPClient http;
  http.setReuse(true);
  http.setTimeout(2500);
  if (http.begin(tlsClient, url)) {
    int code = http.GET();
    http.end();
    tlsWarm = (code > 0);
#if DEBUG_SERIAL
    Serial.printf("TLS warm-up code=%d\n", code);
#endif
  }
}

// ==========================================
// WEB SERVER RUTE (registrirane samo ENKRAT)
// ==========================================
void registerRoutesOnce() {
  if (routesRegistered) return;
  routesRegistered = true;

  webServer.on("/", HTTP_GET, []() {
    webServer.send_P(200, "text/html; charset=utf-8", LOCAL_HTML);
  });

  webServer.on("/status", HTTP_GET, []() {
    String ip = localMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
    String json = "{";
    json += "\"mode\":\"" + String(localMode ? "local" : "cloud") + "\",";
    json += "\"deviceId\":\"" + jsonEscape(DEVICE_ID) + "\",";
    json += "\"ssid\":\"" + jsonEscape(savedSsid) + "\",";
    json += "\"ip\":\"" + ip + "\",";
    json += "\"rssi\":" + String(localMode ? 0 : WiFi.RSSI()) + ",";
    json += "\"threshold\":" + String(CHANGE_THRESHOLD) + ",";
    json += "\"lastHit\":\"" + jsonEscape(lastHitStr) + "\",";
    json += "\"hits\":" + String(hitCounter) + ",";
    json += "\"tlsWarm\":" + String(tlsWarm ? "true" : "false") + ",";
    json += "\"uptime\":" + String(millis());
    json += "}";
    webServer.send(200, "application/json", json);
  });

  webServer.on("/scan", HTTP_GET, []() {
    int n = WiFi.scanNetworks();
    String json = "[";
    for (int i = 0; i < n; i++) {
      if (i > 0) json += ",";
      json += "{\"ssid\":\"" + jsonEscape(WiFi.SSID(i)) + "\",\"rssi\":" + String(WiFi.RSSI(i)) + "}";
    }
    json += "]";
    WiFi.scanDelete();
    webServer.send(200, "application/json", json);
  });

  webServer.on("/recal", HTTP_POST, []() {
    calibrateMatrix();
    webServer.send(200, "application/json", "{\"ok\":true}");
  });

  webServer.on("/save-wifi", HTTP_POST, []() {
    String newSsid = webServer.arg("ssid");
    String newPass = webServer.arg("pass");
    newSsid.trim();
    if (newSsid.length() == 0) {
      webServer.send(400, "text/plain; charset=utf-8", "Manjka SSID");
      return;
    }
    if (newPass.length() == 0 && newSsid == savedSsid) {
      newPass = savedPass;
    }
    prefs.putString("ssid", newSsid);
    prefs.putString("pass", newPass);
    prefs.putBool("localMode", false);
    webServer.send(200, "text/html; charset=utf-8",
      "<!DOCTYPE html><html lang='sl'><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width,initial-scale=1'></head>"
      "<body style='background:#0b0e14;color:#fff;font-family:sans-serif;text-align:center;padding:30px'>"
      "<h2>✅ Shranjeno! Ponovno zaganjam...</h2><p>Povezujem na: " + jsonEscape(newSsid) + "</p></body></html>");
    delay(700);
    ESP.restart();
  });

  webServer.on("/wifi-mode", HTTP_POST, []() {
    prefs.putBool("localMode", false);
    webServer.send(200, "application/json", "{\"ok\":true}");
    delay(300);
    ESP.restart();
  });
}

// ==========================================
// WI-FI IN LOCAL NAČIN
// ==========================================
void startLocalMode(bool persistPref) {
  localMode = true;
  tlsWarm = false;
  if (persistPref) prefs.putBool("localMode", true);

  MDNS.end();
  WiFi.disconnect(true);
  delay(150);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);

  registerRoutesOnce();
  webServer.begin();
  if (!wsRunning) {
    localWs.begin();
    wsRunning = true;
  }
  blinkLed(1, 220);
}

bool connectWifiWithFallback() {
  WiFi.softAPdisconnect(true);
  delay(150);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false); // Brez Wi-Fi spanja = najnižja latenca!
  WiFi.begin(savedSsid.c_str(), savedPass.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {
    digitalWrite(LED_PIN, !digitalRead(LED_PIN));
    delay(200);
  }
  digitalWrite(LED_PIN, LOW);

  if (WiFi.status() == WL_CONNECTED) {
    localMode = false;
    prefs.putBool("localMode", false);

    MDNS.end();
    MDNS.begin("pikado");
    registerRoutesOnce();
    webServer.begin();
    if (!wsRunning) {
      localWs.begin(); // Lokalni WS deluje tudi na domačem Wi-Fi (<5 ms)!
      wsRunning = true;
    }

    warmUpFirebase(); // Ogrej TLS še pred prvim metom!
    blinkLed(2, 160);
    return true;
  }

  // Začasni failover na Local AP — ne prepiše preference v flashu
  startLocalMode(false);
  return false;
}

// ==========================================
// POŠILJANJE ZADETKA (WS + FIREBASE PATCH)
// ==========================================
void sendFirebaseHit(const String& hit) {
  if (WiFi.status() != WL_CONNECTED) return;

  String url = String(FIREBASE_BASE_URL) + "/pikado/" + String(DEVICE_ID) + ".json";
  String payload = "{\"hit\":\"" + hit + "\",\"ts\":" + String(millis()) + ",\"n\":" + String(hitCounter) + "}";

  HTTPClient http;
  http.setReuse(true);
  http.setTimeout(1800);
  if (http.begin(tlsClient, url)) {
    http.addHeader("Content-Type", "application/json");
    int code = http.PATCH(payload);
    if (code < 0) {
      http.end();
      tlsClient.stop();
      tlsClient.setInsecure();
      if (http.begin(tlsClient, url)) {
        http.addHeader("Content-Type", "application/json");
        code = http.PATCH(payload);
      }
    }
    tlsWarm = (code > 0);
#if DEBUG_SERIAL
    Serial.printf("PATCH %s #%lu -> %d\n", hit.c_str(), hitCounter, code);
#endif
    http.end();
  }
}

void publishHit(const String& hit) {
  hitCounter++;
  lastHitStr = hit;
  lastHitTs = millis();

  // Najprej TAKOJ lokalni WebSocket (< 5 ms!)
  if (wsRunning) {
    String payload = hit;
    localWs.broadcastTXT(payload);
  }
  // V oblačnem načinu pošlji še v Firebase (topla TLS seja!)
  if (!localMode) {
    sendFirebaseHit(hit);
  }
}

// ==========================================
// SETUP & LOOP
// ==========================================
void setup() {
#if DEBUG_SERIAL
  Serial.begin(115200);
  delay(150);
#endif

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);

  for (int i = 0; i < 20; i++) {
#if USE_INPUT_PULLUP
    if (pins[i] < 34) pinMode(pins[i], INPUT_PULLUP);
    else pinMode(pins[i], INPUT);
#else
    pinMode(pins[i], INPUT);
#endif
  }

  prefs.begin("pikado", false);
  savedSsid = prefs.getString("ssid", DEFAULT_SSID);
  savedPass = prefs.getString("pass", DEFAULT_PASS);
  localMode = prefs.getBool("localMode", false);

  if (localMode) {
    startLocalMode(true);
  } else {
    connectWifiWithFallback();
  }

  delay(350);
  calibrateMatrix();
  digitalWrite(LED_PIN, LOW);
}

void loop() {
  if (ledOffAt && (long)(millis() - ledOffAt) >= 0) {
    digitalWrite(LED_PIN, LOW);
    ledOffAt = 0;
  }

  webServer.handleClient();
  if (wsRunning) localWs.loop();

  if (!localMode && WiFi.status() != WL_CONNECTED) {
    if (millis() - lastWifiRetry > 5000) {
      lastWifiRetry = millis();
      connectWifiWithFallback();
    }
  }

  if (millis() - lastHitTime < HIT_DEBOUNCE_MS) return;

  int currentLow[20];
  sampleMatrix(currentLow);

  int bestA = -1, diffA = 0;
  int bestB = -1, diffB = 0;
  for (int i = 0; i < 20; i++) {
    int diff = abs(currentLow[i] - baselineLow[i]);
    if (diff > diffA) {
      diffB = diffA; bestB = bestA;
      diffA = diff;  bestA = i;
    } else if (diff > diffB) {
      diffB = diff;  bestB = i;
    }
  }

  if (bestA != -1 && bestB != -1 && diffA >= CHANGE_THRESHOLD && diffB >= CHANGE_THRESHOLD) {
    lastHitTime = millis();
    int first = min(bestA, bestB);
    int second = max(bestA, bestB);

    pulseLedNonBlocking(35);

    // 3x zaporedni pritisk na Double 1 (1-18) preklopi med Local in Wi-Fi (Oblak)
    if (first == D1_PIN_A && second == D1_PIN_B) {
      if (millis() - lastD1ClickTime < 2500) d1ClickCount++;
      else d1ClickCount = 1;
      lastD1ClickTime = millis();

      if (d1ClickCount >= 3) {
        d1ClickCount = 0;
        if (localMode) connectWifiWithFallback();
        else startLocalMode(true);
        return;
      }
    } else {
      d1ClickCount = 0;
    }

    publishHit(String(first) + "-" + String(second));
  }
}
