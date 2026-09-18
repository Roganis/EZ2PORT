/* The editor pages' shared furniture, served at /ui.js (EDITOR-ROADMAP.md
   Q1 and Q4): the "the editor has ended" banner, a status line that does
   not block the page the way alert() did, and a spinner for the routes
   that take seconds. The confirm() dialogs STAY - a destructive action is
   still acknowledged; only the telling-you-afterwards is this. */
function notify(text, ok){
  if(text===undefined||text===null)text="";
  let t=document.getElementById("toast");
  if(!t){t=document.createElement("div");t.id="toast";
    t.style.cssText="position:fixed;left:10px;bottom:10px;z-index:100;max-width:60vw;white-space:pre-wrap;"+
      "padding:7px 10px;border-radius:4px;font:13px system-ui,sans-serif;box-shadow:0 2px 8px #0008;cursor:pointer";
    t.onclick=()=>{t.hidden=true;};document.body.appendChild(t);}
  clearTimeout(t._fade);
  t.textContent=text;t.hidden=!text;
  t.style.background=ok===false?"#7a1a1a":"#24406a";
  t.style.color=ok===false?"#fee":"#dde";
  /* an error stays until the next action; a note goes by itself */
  if(ok!==false&&text)t._fade=setTimeout(()=>{t.hidden=true;},6000);
  return t;}
/* A spinner with what it is waiting for, and how long it usually takes.
   Returns the function that ends it. */
function busy(label, seconds){
  let b=document.getElementById("busy");
  if(!b){b=document.createElement("div");b.id="busy";
    b.style.cssText="position:fixed;right:10px;bottom:10px;z-index:100;display:flex;gap:8px;align-items:center;"+
      "padding:7px 10px;border-radius:4px;background:#262a33;color:#cde;font:13px system-ui,sans-serif;box-shadow:0 2px 8px #0008";
    const sp=document.createElement("div");sp.id="busyspin";
    sp.style.cssText="width:12px;height:12px;border:2px solid #557;border-top-color:#9cf;border-radius:50%;animation:ez2spin .8s linear infinite";
    const st=document.createElement("style");st.textContent="@keyframes ez2spin{to{transform:rotate(360deg)}}";
    document.head.appendChild(st);const tx=document.createElement("span");tx.id="busytext";
    b.append(sp,tx);document.body.appendChild(b);}
  b.hidden=false;
  const t0=Date.now();
  const paint=()=>{const el=Date.now()-t0;
    document.getElementById("busytext").textContent=
      label+(seconds?"  (about "+seconds+" s":"  (")+(el>1500?", "+(el/1000).toFixed(0)+" s so far)":seconds?")":")");};
  paint();b._tick=setInterval(paint,500);
  return ()=>{clearInterval(b._tick);b.hidden=true;};}
/* Q1: the server can end (the idle exit, or Ctrl+C in its terminal). Say so
   instead of letting every button fail silently. */
function editorGone(on){let d=document.getElementById("gone");
  if(!d){d=document.createElement("div");d.id="gone";
    d.style.cssText="position:fixed;left:0;right:0;top:0;z-index:99;background:#7a1a1a;color:#fee;padding:6px 10px;font:13px system-ui,sans-serif";
    d.textContent="the editor has ended - run ./clipedit.sh again, then reload this page";
    document.body.appendChild(d);}
  d.hidden=!on;}
setInterval(()=>fetch("/ping").then(r=>editorGone(!r.ok)).catch(()=>editorGone(true)),5000);
