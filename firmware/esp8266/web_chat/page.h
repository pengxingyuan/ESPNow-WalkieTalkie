/* Auto-extracted web page (kept out of the .ino so the Arduino
 * prototype generator does not parse the JavaScript as C++). */
#ifndef WEB_CHAT_PAGE_H
#define WEB_CHAT_PAGE_H
#include <Arduino.h>

static const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="zh">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP-NOW Web Chat</title>
<style>
:root{--bg:#000;--bar:#080808;--line:#242424;--fg:#f2f2f2;--mut:#8a8a8a;--grn:#39ff14;}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--fg);font:15px/1.45 -apple-system,"Segoe UI",Roboto,"Noto Sans SC",sans-serif;}
header{position:sticky;top:0;background:var(--bar);border-bottom:1px solid var(--line);padding:10px 12px;display:flex;justify-content:space-between;align-items:center}
header b{font-size:15px;letter-spacing:.5px}
#st{color:var(--grn);font-size:12px}
#log{padding:12px 10px 90px;display:flex;flex-direction:column;gap:8px}
.m{max-width:82%;padding:8px 10px;border-radius:8px;word-break:break-word;white-space:pre-wrap}
.in{align-self:flex-start;background:#141414;border:1px solid #2e2e2e}
.from{display:block;font-size:11px;color:var(--grn);margin-bottom:2px;opacity:.85}
.out{align-self:flex-end;background:var(--grn);color:#000}
.sys{align-self:center;color:var(--mut);font-size:12px}
footer{position:fixed;left:0;right:0;bottom:0;background:var(--bar);border-top:1px solid var(--line);padding:8px 10px;display:flex;gap:8px;flex-wrap:wrap;z-index:5}
footer input{flex:1;min-width:120px;background:#0d0d0d;border:1px solid var(--line);color:var(--fg);padding:10px;border-radius:6px;font-size:15px}
footer button{background:#0d0d0d;border:1px solid var(--grn);color:var(--grn);border-radius:6px;padding:8px 12px;font-size:13px}
footer button.prim{background:var(--grn);color:#000;border-color:var(--grn)}
#hint{padding:4px 12px 0;color:var(--mut);font-size:11px}
#namebox{display:flex;gap:6px;padding:6px 10px}
#namebox input{flex:1;background:#0d0d0d;border:1px solid var(--line);color:var(--fg);padding:8px;border-radius:6px;font-size:13px}
#namebox button{background:#0d0d0d;border:1px solid var(--grn);color:var(--grn);border-radius:6px;padding:6px 10px;font-size:12px}
#drawbox{padding:8px 10px 0;border-bottom:1px solid var(--line)}
#dhead{display:flex;justify-content:space-between;align-items:center;color:var(--grn);font-size:13px;margin-bottom:6px;gap:8px}
#sw{display:flex;gap:8px;align-items:center}
#dhead .sw{width:24px;height:24px;border-radius:50%;border:2px solid #444;padding:0;background:#111}
#dhead .sw.red{background:#ff3b30}
#dhead .sw.grn{background:#39ff14}
#dhead .sw.blu{background:#0a84ff}
#dhead .sw.sel{border-color:#fff}
#dhead button{background:#0d0d0d;border:1px solid var(--line);color:var(--fg);border-radius:6px;padding:5px 10px;font-size:12px}
#cv{display:block;width:100%;height:auto;background:#000;border:1px solid var(--line);border-radius:8px;touch-action:none}
#dst{color:var(--mut);font-size:11px;padding:4px 0 8px}
</style>
</head>
<body>
<header><b id="nm">ESP-NOW WEB CHAT</b><span id="st">...</span></header>
<div id="namebox"><input id="nmInp" placeholder="node name"><button onclick="setName()">SET NAME</button></div>
<div id="hint">AP: ESP-NOW-CHAT / 12345678 · 本页与 ESP32 对讲机互通</div>
<div id="drawbox">
  <div id="dhead"><span>画板</span><span id="sw"><button class="sw red" data-c="1"></button><button class="sw grn sel" data-c="2"></button><button class="sw blu" data-c="3"></button></span><button id="btnClear">清空</button></div>
  <canvas id="cv" width="240" height="320"></canvas>
  <div id="dst">在手机上画：会同步到其他手机和 S3 的 DRAW 页</div>
</div>
<div id="log"></div>
<footer>
  <input id="inp" placeholder="输入文字…" onkeydown="if(event.key==='Enter')send()">
  <button class="prim" onclick="send()">SEND</button>
  <button onclick="quick('OK')">OK</button>
  <button onclick="quick('HI')">HI</button>
  <button onclick="quick('COMING')">COMING</button>
</footer>
<script>
let last=0;
const log=document.getElementById('log');
function add(from, text, cls){
  const d=document.createElement('div');
  d.className='m '+cls;
  if(cls==='in' && from && from!=='?'){
    const f=document.createElement('span'); f.className='from'; f.textContent=from; d.appendChild(f);
  }
  d.appendChild(document.createTextNode(text));
  log.appendChild(d);
  window.scrollTo(0, document.body.scrollHeight);
}
async function poll(){
  try{
    const r=await fetch('/api/messages?since='+last);
    const j=await r.json();
    document.getElementById('st').textContent=j.status;
    for(const m of j.msgs){ add(m[2], m[3], m[1]==='out'?'out':'in'); }
    document.getElementById('nm').textContent = j.name;
    const ni=document.getElementById('nmInp');
    if(document.activeElement!==ni) ni.value = j.name;
    last=j.next;
  }catch(e){ document.getElementById('st').textContent='offline'; }
  setTimeout(poll, 800);
}
async function send(){
  const t=document.getElementById('inp').value.trim();
  if(!t) return;
  document.getElementById('inp').value='';
  try{ await fetch('/api/send',{method:'POST',headers:{'Content-Type':'text/plain'},body:t}); }catch(e){}
}
function quick(t){ document.getElementById('inp').value=t; send(); }
async function setName(){
  const n=document.getElementById('nmInp').value.trim();
  if(!n) return;
  try{ await fetch('/api/name',{method:'POST',headers:{'Content-Type':'text/plain'},body:n}); }catch(e){}
}

/* ---------------- drawing board ---------------- */
const cv=document.getElementById('cv');
const ctx=cv.getContext('2d');
const COLORS={1:'#ff3b30',2:'#39ff14',3:'#0a84ff'};
let strokeColor=2;
ctx.fillStyle='#000'; ctx.fillRect(0,0,cv.width,cv.height);
ctx.strokeStyle=COLORS[strokeColor]; ctx.fillStyle=COLORS[strokeColor];
ctx.lineWidth=3; ctx.lineCap='round'; ctx.lineJoin='round';
document.querySelectorAll('.sw').forEach(function(b){
  b.onclick=function(){
    strokeColor=parseInt(b.getAttribute('data-c'),10)||2;
    document.querySelectorAll('.sw').forEach(function(x){ x.classList.remove('sel'); });
    b.classList.add('sel');
    ctx.strokeStyle=COLORS[strokeColor]; ctx.fillStyle=COLORS[strokeColor];
  };
});
let drawSince=0, drawing=false, lastPt=null, remoteLast=null;
let pending=[], lastSent=null, firstPacket=true, lastFlush=0;

function ptFromEvent(e){
  const r=cv.getBoundingClientRect();
  const x=(e.clientX-r.left)*cv.width/r.width;
  const y=(e.clientY-r.top)*cv.height/r.height;
  return [Math.max(0,Math.min(cv.width-1,x)), Math.max(0,Math.min(cv.height-1,y))];
}
function normPt(p){
  return [Math.round(p[0]*255/(cv.width-1)), Math.round(p[1]*255/(cv.height-1))];
}
function bytesToB64(u){
  let s='';
  for(let i=0;i<u.length;i+=0x8000){ s+=String.fromCharCode.apply(null,u.subarray(i,i+0x8000)); }
  return btoa(s);
}
function b64ToBytes(s){
  const bin=atob(s); const u=new Uint8Array(bin.length);
  for(let i=0;i<bin.length;i++)u[i]=bin.charCodeAt(i);
  return u;
}
function sendPacket(flags, pts){
  const arr=new Uint8Array(3+pts.length*2);
  arr[0]=flags; arr[1]=strokeColor; arr[2]=pts.length;
  for(let i=0;i<pts.length;i++){ arr[3+i*2]=pts[i][0]; arr[4+i*2]=pts[i][1]; }
  fetch('/api/draw/send',{method:'POST',headers:{'Content-Type':'text/plain'},body:bytesToB64(arr)}).catch(function(){});
}
function flushDraw(endFlag){
  if(!pending.length && !endFlag) return;
  const pts=[];
  if(!firstPacket && lastSent) pts.push(lastSent);
  for(const p of pending) pts.push(p);
  if(pts.length===0 && !endFlag) return;
  let flags=0;
  if(firstPacket) flags|=1;
  if(endFlag) flags|=2;
  sendPacket(flags, pts);
  if(pending.length) lastSent=pending[pending.length-1];
  pending=[]; firstPacket=false; lastFlush=Date.now();
  if(endFlag){ firstPacket=true; lastSent=null; }
}
function addPending(p){
  pending.push(normPt(p));
  const now=Date.now();
  if(pending.length>=8 || now-lastFlush>60) flushDraw(0);
}
cv.addEventListener('pointerdown',function(e){
  e.preventDefault();
  try{cv.setPointerCapture(e.pointerId);}catch(err){}
  const p=ptFromEvent(e);
  drawing=true; lastPt=p; pending=[]; firstPacket=true; lastSent=null;
  ctx.strokeStyle=COLORS[strokeColor]; ctx.fillStyle=COLORS[strokeColor];
  ctx.beginPath(); ctx.arc(p[0],p[1],1.6,0,Math.PI*2); ctx.fill();
  addPending(p);
  flushDraw(0);
});
cv.addEventListener('pointermove',function(e){
  if(!drawing) return;
  e.preventDefault();
  const p=ptFromEvent(e);
  if(lastPt){
    ctx.beginPath(); ctx.moveTo(lastPt[0],lastPt[1]); ctx.lineTo(p[0],p[1]); ctx.stroke();
  }
  lastPt=p;
  addPending(p);
});
function endStroke(e){
  if(!drawing) return;
  e.preventDefault();
  drawing=false;
  flushDraw(2);
  lastPt=null;
}
cv.addEventListener('pointerup',endStroke);
cv.addEventListener('pointercancel',endStroke);
cv.addEventListener('pointerleave',function(e){ if(drawing) endStroke(e); });

function clearBoard(){
  ctx.fillStyle='#000'; ctx.fillRect(0,0,cv.width,cv.height);
  ctx.fillStyle=COLORS[strokeColor];
  remoteLast=null;
}
document.getElementById('btnClear').onclick=function(){
  clearBoard();
  sendPacket(4,[]);
};
function renderRemote(bytes){
  if(bytes.length<3) return;
  const flags=bytes[0];
  const count=bytes[2];
  if((flags&4) || count===0){
    if(flags&4){ clearBoard(); }
    return;
  }
  ctx.strokeStyle=COLORS[bytes[1]]||COLORS[2];
  const pts=[];
  for(let i=0;i<count && 3+i*2+1<bytes.length;i++){
    pts.push([bytes[3+i*2]*cv.width/255, bytes[4+i*2]*cv.height/255]);
  }
  if(!pts.length) return;
  if(flags&1) remoteLast=null;
  if(remoteLast){
    ctx.beginPath(); ctx.moveTo(remoteLast[0],remoteLast[1]); ctx.lineTo(pts[0][0],pts[0][1]); ctx.stroke();
  }
  for(let i=1;i<pts.length;i++){
    ctx.beginPath(); ctx.moveTo(pts[i-1][0],pts[i-1][1]); ctx.lineTo(pts[i][0],pts[i][1]); ctx.stroke();
  }
  remoteLast=pts[pts.length-1];
  ctx.strokeStyle=COLORS[strokeColor];
}
async function pollDraw(){
  try{
    const r=await fetch('/api/draw?since='+drawSince,{cache:'no-store'});
    const j=await r.json();
    if(j.next)drawSince=j.next;
    for(const b of j.frames||[]){ renderRemote(b64ToBytes(b)); }
  }catch(e){}
  setTimeout(pollDraw,180);
}
poll();
pollDraw();
</script>
</body>
</html>)HTML";

#endif /* WEB_CHAT_PAGE_H */
