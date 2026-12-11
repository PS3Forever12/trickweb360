from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
import subprocess, threading, sys, tempfile
from pathlib import Path
class Server(BaseHTTPRequestHandler):
 def do_GET(self):
  scripts={
   '/dep.js':"export const title='working';",
   '/modules/main.js':"import {title} from '../dep.js';export {title};",
   '/dynamic.js':"export const num=7; export const moduleURL=import.meta.url;"
  }
  if self.path=='/api': mime='application/json';body='{"label":"API"}'
  elif self.path in scripts: mime='application/javascript';body=scripts[self.path]
  else: self.send_error(404);return
  self.send_response(200);self.send_header('Content-Type',mime);self.end_headers();self.wfile.write(body.encode())
with ThreadingHTTPServer(('127.0.0.1',0),Server) as server:
 threading.Thread(target=server.serve_forever,daemon=True).start()
 with tempfile.TemporaryDirectory() as folder:
  fixture=Path(folder)/'spa.html'
  fixture.write_text("""<p id=status>pending</p><main id=app></main><a id=native href=/leave>Link</a>
 <script type=module>
 import {title} from './modules/main.js';
 const status=document.getElementById('status');
 const check=(v,msg)=>{if(!v)throw new Error(msg);};
 (async()=>{
 const app=document.querySelector('#app');
 const records=[];
 const observer=new MutationObserver(batch=>records.push(...batch));
 observer.observe(app,{childList:true,subtree:true,attributes:true,attributeOldValue:true,characterData:true});
 const btn=document.createElement('button'),txt=document.createTextNode('old');
 btn.id='dynamic';btn.appendChild(txt);app.appendChild(btn);txt.data=title;btn.id='ready';
 check(btn===app.querySelector('#ready')&&btn===document.getElementById('ready'),'identity/query');
 const host=document.createElement('div');
 host.innerHTML='<i id=frommarkup>fragment</i>';
 check(host.querySelector('#frommarkup').textContent==='fragment'&&host.innerHTML.includes('fragment'),'HTML fragment');

 const trace=[];
 globalThis.addEventListener('demo',()=>trace.push('window'),true);
 app.addEventListener('demo',()=>trace.push('capture'),true);
 btn.addEventListener('demo',e=>{check(e.detail===7&&e.eventPhase===2,'custom event');e.preventDefault();trace.push('target');},{once:true});
 app.addEventListener('demo',()=>trace.push('bubble'));
 const mod=await import('./dynamic.js');
 check(mod.moduleURL.endsWith('/dynamic.js'),'import.meta.url');
 check(!btn.dispatchEvent(new CustomEvent('demo',{bubbles:true,cancelable:true,detail:mod.num})),'preventDefault');
 check(trace.join()==='window,capture,target,bubble','event order '+trace.join());
 const api=await (await fetch('/api')).json();
 const aborted=requestAnimationFrame(()=>status.textContent='FAIL canceled frame');
 cancelAnimationFrame(aborted);
 requestAnimationFrame(stamp=>{try{
 check(typeof stamp==='number'&&stamp>=0,'RAF timestamp');
 check(records.some(r=>r.type==='childList')&&records.some(r=>r.type==='characterData')&&
       records.some(r=>r.type==='attributes'&&r.oldValue==='dynamic'),'observer records');
 check(txt.textContent==='working'&&api.label==='API','module and fetch');
 observer.disconnect();btn.remove();check(btn.parentNode===null&&btn.textContent==='working','detached');
 document.getElementById('native').addEventListener('click',e=>{
   status.textContent='PASS';e.preventDefault();
 },{once:true});
 status.textContent='PASS';
 }catch(e){status.textContent='FAIL '+e.message;}});
 })().catch(e=>status.textContent='FAIL '+e.message);
 </script>""")
  subprocess.run([sys.argv[1],f'http://127.0.0.1:{server.server_port}/',str(fixture)],check=True)
