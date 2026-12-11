#ifndef TRICK_FETCH_BOOTSTRAP_H
#define TRICK_FETCH_BOOTSTRAP_H

/* Evaluated in the document runtime. Only the closure can call the native queue. */
#define FETCH_BOOTSTRAP \
    "((start,parseJSON)=>{" \
    "if(typeof start!=='function')return;" \
    "delete globalThis.__startFetch;delete globalThis.__fetchParseJSON;" \
    "class Headers{" \
    "  #map=new Map();" \
    "  constructor(raw){for(const line of raw.split('\\n')){" \
    "    const i=line.indexOf(':');if(i<=0)continue;const key=line.slice(0,i).toLowerCase();" \
    "    const value=line.slice(i+1).trim();this.#map.set(key,this.#map.has(key)?this.#map.get(key)+', '+value:value);}}" \
    "  get(name){return this.#map.get(String(name).toLowerCase())??null;}" \
    "  has(name){return this.#map.has(String(name).toLowerCase());}" \
    "  forEach(fn,thisArg){this.#map.forEach((value,key)=>fn.call(thisArg,value,key,this));}" \
    "}" \
    "class Response{" \
    "  #body;#bytes;#type;#used=false;" \
    "  constructor(data){this.status=data.status;this.ok=data.status>=200&&data.status<300;" \
    "    this.url=data.url;this.#body=data.body;this.#bytes=data.bytes;this.#type=data.type;" \
    "    this.headers=new Headers(data.headers);}" \
    "  get bodyUsed(){return this.#used;}" \
    "  #consume(){if(this.#used)throw new TypeError('Body already read');this.#used=true;}" \
    "  async text(){this.#consume();return this.#body;}" \
    "  async json(){return parseJSON(await this.text());}" \
    "  async arrayBuffer(){this.#consume();return new Uint8Array(this.#bytes);}" \
    "  async blob(){this.#consume();const text=this.#body;return {type:this.#type,size:this.#bytes.byteLength,text:async()=>text};}" \
    "}" \
    "globalThis.Response=Response;" \
    "const observers=new WeakMap();" \
    "class AbortSignal{" \
    "  constructor(key){if(key!==observers)throw new TypeError('Illegal constructor');" \
    "    observers.set(this,{aborted:false,listeners:new Set()});}" \
    "  get aborted(){return observers.get(this).aborted;}" \
    "  addEventListener(type,fn){if(type==='abort'&&typeof fn==='function')observers.get(this).listeners.add(fn);}" \
    "  removeEventListener(type,fn){if(type==='abort')observers.get(this).listeners.delete(fn);}" \
    "}" \
    "const abortError=()=>Object.assign(new Error('Request aborted'),{name:'AbortError'});" \
    "class AbortController{" \
    "  #signal=new AbortSignal(observers);get signal(){return this.#signal;}" \
    "  abort(){const state=observers.get(this.#signal);if(state.aborted)return;state.aborted=true;" \
    "    for(const fn of [...state.listeners])try{fn.call(this.#signal,{type:'abort',target:this.#signal});}catch(e){console.error(e);}" \
    "    state.listeners.clear();}" \
    "}" \
    "globalThis.AbortController=AbortController;globalThis.AbortSignal=AbortSignal;" \
    "globalThis.fetch=async (url,options={})=>{" \
    "  const method=String(options.method==null?'GET':options.method).toUpperCase();" \
    "  const address=String(url),body=options.body==null?null:String(options.body), signal=options.signal;" \
    "  const watch=signal==null?null:observers.get(signal);" \
    "  if(signal!=null&&!watch)throw new TypeError('Invalid AbortSignal');" \
    "  if(watch&&watch.aborted)throw abortError();" \
    "  const mode=options.credentials===undefined?'same-origin':String(options.credentials);" \
    "  const credentials=mode==='same-origin'?0:mode==='omit'?1:mode==='include'?2:-1;" \
    "  if(credentials<0)throw new TypeError('Invalid credentials mode');" \
    "  let pending,cancel;try{pending=start(address,method,body,undefined,credentials);cancel=()=>pending.cancel();" \
    "    if(watch)watch.listeners.add(cancel);return new Response(await pending);}" \
    "  catch(e){if(e&&e.name==='AbortError')throw e;throw new TypeError(String(e));}" \
    "  finally{if(watch&&cancel)watch.listeners.delete(cancel);}" \
    "};" \
    "class XMLHttpRequest{" \
    "  #method;#url;#headers;#pending;#version=0;#sent=false;" \
    "  readyState=0;status=0;responseText='';withCredentials=false;onload=null;onerror=null;onabort=null;onreadystatechange=null;" \
    "  #event(type){const fn=this['on'+type];if(typeof fn==='function'){" \
    "    try{fn.call(this,{type,target:this,currentTarget:this});}catch(e){console.error(e);}}}" \
    "  #change(state){this.readyState=state;this.#event('readystatechange');}" \
    "  open(method,url,async=true){if(!async)throw new TypeError('Synchronous XHR is unsupported');" \
    "    method=String(method).toUpperCase();if(method!=='GET'&&method!=='POST')throw new TypeError('Unsupported method');" \
    "    this.#method=method;this.#url=String(url);this.#headers=new Map();this.#version++;if(this.#pending)this.#pending.cancel();this.#pending=null;this.#sent=false;" \
    "    this.status=0;this.responseText='';this.#change(1);}" \
    "  setRequestHeader(name,value){if(this.readyState!==1||this.#sent)throw new Error('InvalidStateError');" \
    "    name=String(name).toLowerCase();value=String(value).trim();" \
    "    if(!/^[a-z0-9!#$%&'*+.^_`|~-]+$/.test(name)||/[\\r\\n\\x00]/.test(value))throw new TypeError('Invalid header');" \
    "    this.#headers.set(name,this.#headers.has(name)?this.#headers.get(name)+', '+value:value);}" \
    "  abort(){if(!this.#pending)return;const version=++this.#version;" \
    "    this.#pending.cancel();this.#pending=null;this.#pending=null;this.status=0;this.responseText='';this.#change(4);" \
    "    if(version===this.#version){this.#event('abort');if(version===this.#version)this.readyState=0;}}" \
    "  send(body=null){if(this.readyState!==1||this.#sent)throw new Error('InvalidStateError');" \
    "    this.#sent=true;const version=this.#version;" \
    "    const headers=Array.from(this.#headers,([key,value])=>key+': '+value).join('\\n');" \
    "    const fail=()=>{if(version!==this.#version)return;this.#pending=null;this.status=0;this.responseText='';this.#change(4);" \
    "      if(version===this.#version)this.#event('error');};" \
    "    let pending;try{pending=start(this.#url,this.#method,this.#method==='GET'||body==null?null:String(body),headers,this.withCredentials?2:0);}" \
    "    catch(e){Promise.reject(e).catch(fail);return;}" \
    "    this.#pending=pending;pending.then(data=>{if(version!==this.#version)return;this.#pending=null;this.status=data.status;this.#change(2);" \
    "      if(version!==this.#version)return;this.responseText=data.body;this.#change(3);" \
    "      if(version!==this.#version)return;this.#change(4);if(version===this.#version)this.#event('load');},fail);}" \
    "}" \
    "globalThis.XMLHttpRequest=XMLHttpRequest;" \
    "})(globalThis.__startFetch,globalThis.__fetchParseJSON);"

#endif
