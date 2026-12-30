// Chrome ohne Fenster über CDP: Seite öffnen, Skript ausführen, Bilder schießen
import {spawn} from 'node:child_process'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
export async function browser(w,h,scale=2){
  const dir=fs.mkdtempSync(path.join(os.tmpdir(),'cdp-'));
  const p=spawn('/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',['--headless=new', '--use-mock-keychain','--remote-debugging-port=0','--user-data-dir='+dir,'--hide-scrollbars','--no-first-run','--allow-file-access-from-files','about:blank'],{stdio:['ignore','ignore','pipe']});
  const url=await new Promise(r=>p.stderr.on('data',d=>{const m=/ws:\/\/\S+/.exec(d);if(m)r(m[0])}));
  const port=new URL(url).port;
  const t=(await (await fetch(`http://127.0.0.1:${port}/json`)).json()).find(x=>x.type==='page');
  const ws=new WebSocket(t.webSocketDebuggerUrl); await new Promise(r=>ws.onopen=r);
  let id=0;const w8=new Map();ws.onmessage=e=>{const m=JSON.parse(e.data);if(w8.has(m.id)){w8.get(m.id)(m);w8.delete(m.id)}};
  const s=(method,params={})=>new Promise(r=>{w8.set(++id,r);ws.send(JSON.stringify({id,method,params}))});
  await s('Emulation.setDeviceMetricsOverride',{width:w,height:h,deviceScaleFactor:scale,mobile:w<600});
  const warte=ms=>new Promise(r=>setTimeout(r,ms));
  return {s,warte,async geh(u,ms=1500){await s('Page.navigate',{url:u});await warte(ms)},
    async js(x){const r=await s('Runtime.evaluate',{expression:x,awaitPromise:true,returnByValue:true});if(r.result?.exceptionDetails)throw Error(JSON.stringify(r.result.exceptionDetails).slice(0,400));return r.result?.result?.value},
    async bild(f,o={}){const r=await s('Page.captureScreenshot',{format:'png',...o});fs.writeFileSync(f,Buffer.from(r.result.data,'base64'))},
    async zu(){await s('Browser.close').catch(()=>{});p.kill();await warte(300);fs.rmSync(dir,{recursive:true,force:true})}};
}
