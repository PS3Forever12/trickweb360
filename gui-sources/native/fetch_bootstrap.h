/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TRICK_FETCH_BOOTSTRAP_H
#define TRICK_FETCH_BOOTSTRAP_H

/* Evaluated in the document runtime. Only the closure can call the native queue. */
#define FETCH_BOOTSTRAP \
    "((start,parseJSON)=>{if(typeof start!=='function')return;delete globalThis.__sta" \
    "rtFetch;delete globalThis.__fetchParseJSON;const responseHeaders=Symbol();const " \
    "headerName=name=>{  name=String(name);  if(!/^[A-Za-z0-9!#$%&'*+.^_`|~-]+$/.test" \
    "(name))throw new TypeError('Invalid header name');  return name.toLowerCase();};" \
    "class Headers{  #map=new Map();#immutable=false;  constructor(init={},guard){   " \
    " if(guard===responseHeaders){      for(const line of init.split('\\n')){        c" \
    "onst i=line.indexOf(':');if(i>0)this.append(line.slice(0,i),line.slice(i+1));   " \
    "   }      this.#immutable=true;    }else if(init!==null&&typeof init==='object')" \
    "{      if(typeof init[Symbol.iterator]==='function'){        for(const entry of " \
    "init){          if(entry===null||typeof entry!=='object'||typeof entry[Symbol.it" \
    "erator]!=='function')            throw new TypeError('Expected header pair');   " \
    "       const pair=Array.from(entry);          if(pair.length!==2)throw new TypeE" \
    "rror('Expected header pair');          this.append(pair[0],pair[1]);        }   " \
    "   }else for(const key of Object.keys(init))this.append(key,init[key]);    }else" \
    " throw new TypeError('Invalid headers');  }  #write(name,value,append){    if(th" \
    "is.#immutable)throw new TypeError('Immutable headers');    name=headerName(name)" \
    ";value=String(value).replace(/^[\\t ]+|[\\t ]+$/g,'');    if(/[\\x00-\\x08\\x0a-\\x1f\\" \
    "x7f]/.test(value))throw new TypeError('Invalid header value');    this.#map.set(" \
    "name,append&&this.#map.has(name)?this.#map.get(name)+', '+value:value);  }  appe" \
    "nd(name,value){this.#write(name,value,true);}  set(name,value){this.#write(name," \
    "value,false);}  delete(name){if(this.#immutable)throw new TypeError('Immutable h" \
    "eaders');this.#map.delete(headerName(name));}  get(name){return this.#map.get(he" \
    "aderName(name))??null;}  has(name){return this.#map.has(headerName(name));}  ent" \
    "ries(){return this.#map.entries();}  keys(){return this.#map.keys();}  values(){" \
    "return this.#map.values();}  [Symbol.iterator](){return this.entries();}  forEac" \
    "h(fn,thisArg){this.#map.forEach((value,key)=>fn.call(thisArg,value,key,this));}}" \
    "globalThis.Headers=Headers;const encodeHeaders=headers=>Array.from(headers,([key" \
    ",value])=>key+': '+value).join('\\n');const statusTexts={200:'OK',201:'Created',2" \
    "02:'Accepted',204:'No Content',301:'Moved Permanently',302:'Found',303:'See Othe" \
    "r',304:'Not Modified',307:'Temporary Redirect',308:'Permanent Redirect',400:'Bad" \
    " Request',401:'Unauthorized',403:'Forbidden',404:'Not Found',405:'Method Not All" \
    "owed',409:'Conflict',410:'Gone',413:'Payload Too Large',422:'Unprocessable Entit" \
    "y',429:'Too Many Requests',500:'Internal Server Error',502:'Bad Gateway',503:'Se" \
    "rvice Unavailable',504:'Gateway Timeout'};const statusText=code=>statusTexts[cod" \
    "e]||'';class Response{  #body;#bytes;#type;#used=false;  constructor(data){this." \
    "status=data.status;this.statusText=statusText(data.status);this.ok=data.status>=" \
    "200&&data.status<300;    this.url=data.url;this.#body=data.body;this.#bytes=data" \
    ".bytes;this.#type=data.type;    this.headers=new Headers(data.headers,responseHe" \
    "aders);}  get bodyUsed(){return this.#used;}  #consume(){if(this.#used)throw new" \
    " TypeError('Body already read');this.#used=true;}  async text(){this.#consume();" \
    "return this.#body;}  async json(){return parseJSON(await this.text());}  async a" \
    "rrayBuffer(){this.#consume();return new Uint8Array(this.#bytes);}  async blob(){" \
    "this.#consume();const text=this.#body;return {type:this.#type,size:this.#bytes.b" \
    "yteLength,text:async()=>text};}}globalThis.Response=Response;const observers=new" \
    " WeakMap();class AbortSignal{  constructor(key){if(key!==observers)throw new Typ" \
    "eError('Illegal constructor');    observers.set(this,{aborted:false,listeners:ne" \
    "w Set()});}  get aborted(){return observers.get(this).aborted;}  addEventListene" \
    "r(type,fn){if(type==='abort'&&typeof fn==='function')observers.get(this).listene" \
    "rs.add(fn);}  removeEventListener(type,fn){if(type==='abort')observers.get(this)" \
    ".listeners.delete(fn);}}const abortError=()=>Object.assign(new Error('Request ab" \
    "orted'),{name:'AbortError'});class AbortController{  #signal=new AbortSignal(obs" \
    "ervers);get signal(){return this.#signal;}  abort(){const state=observers.get(th" \
    "is.#signal);if(state.aborted)return;state.aborted=true;    for(const fn of [...s" \
    "tate.listeners])try{fn.call(this.#signal,{type:'abort',target:this.#signal});}ca" \
    "tch(e){console.error(e);}    state.listeners.clear();}}globalThis.AbortControlle" \
    "r=AbortController;globalThis.AbortSignal=AbortSignal;const multipartBoundary=()=" \
    ">'----TrickWeb360'+Math.random().toString(16).slice(2)+Date.now().toString(16);\n" \
    "const buildMultipart=body=>{\n  const boundary=multipartBoundary();let text='';\n " \
    " for(const [name,value] of body.entries()){\n    text+='--'+boundary+'\\r\\nContent" \
    "-Disposition: form-data; name=\"'+String(name).replace(/\"/g,'%22')+'\"\\r\\n\\r\\n'+St" \
    "ring(value).replace(/\\r\\n|\\r|\\n/g,'\\r\\n')+'\\r\\n';\n  }\n  text+='--'+boundary+'--\\" \
    "r\\n';\n  return {body:text,contentType:'multipart/form-data; boundary='+boundary}" \
    ";\n};\nglobalThis.fetch=async (url,options={})=>{\n  const method=String(options.me" \
    "thod==null?'GET':options.method).toUpperCase();\n  const address=String(url),sign" \
    "al=options.signal;\n  let body=options.body==null?null:options.body;\n  const head" \
    "ers=new Headers(options.headers);\n  if(typeof FormData!=='undefined'&&body insta" \
    "nceof FormData){\n    const built=buildMultipart(body);body=built.body;\n    if(!h" \
    "eaders.has('content-type'))headers.set('Content-Type',built.contentType);\n  }els" \
    "e if(body!=null)body=String(body);\n  const watch=signal==null?null:observers.get" \
    "(signal);\n  if(signal!=null&&!watch)throw new TypeError('Invalid AbortSignal');\n" \
    "  if(watch&&watch.aborted)throw abortError();\n  const mode=options.credentials==" \
    "=undefined?'same-origin':String(options.credentials);\n  const credentials=mode==" \
    "='same-origin'?0:mode==='omit'?1:mode==='include'?2:-1;\n  if(credentials<0)throw" \
    " new TypeError('Invalid credentials mode');\n  let pending,cancel;\n  try{\n    pen" \
    "ding=start(address,method,body,encodeHeaders(headers),credentials);\n    cancel=(" \
    ")=>pending.cancel();\n    if(watch)watch.listeners.add(cancel);\n    return new Re" \
    "sponse(await pending);\n  }catch(e){\n    if(e&&e.name==='AbortError')throw e;\n   " \
    " throw new TypeError(String(e));\n  }finally{if(watch&&cancel)watch.listeners.del" \
    "ete(cancel);}\n};\nclass XMLHttpRequest{\n  #method;#url;#headers;#pending;#version" \
    "=0;#sent=false;#raw=null;\n  readyState=0;status=0;statusText='';responseText='';" \
    "response=null;responseType='';responseURL='';withCredentials=false;\n  onload=nul" \
    "l;onerror=null;onabort=null;onreadystatechange=null;onloadend=null;\n  #event(typ" \
    "e){const fn=this['on'+type];if(typeof fn==='function'){\n    try{fn.call(this,{ty" \
    "pe,target:this,currentTarget:this});}catch(e){console.error(e);}}}\n  #change(sta" \
    "te){this.readyState=state;this.#event('readystatechange');}\n  open(method,url,as" \
    "ync=true){if(!async)throw new TypeError('Synchronous XHR is unsupported');\n    m" \
    "ethod=String(method).toUpperCase();if(method!=='GET'&&method!=='POST')throw new " \
    "TypeError('Unsupported method');\n    this.#method=method;this.#url=String(url);t" \
    "his.#headers=new Map();this.#version++;if(this.#pending)this.#pending.cancel();t" \
    "his.#pending=null;this.#sent=false;this.#raw=null;\n    this.status=0;this.status" \
    "Text='';this.responseText='';this.response=null;this.responseURL='';this.#change" \
    "(1);}\n  setRequestHeader(name,value){if(this.readyState!==1||this.#sent)throw ne" \
    "w Error('InvalidStateError');\n    name=String(name).toLowerCase();value=String(v" \
    "alue).trim();\n    if(!/^[a-z0-9!#$%&'*+.^_`|~-]+$/.test(name)||/[\\r\\n\\x00]/.test" \
    "(value))throw new TypeError('Invalid header');\n    this.#headers.set(name,this.#" \
    "headers.has(name)?this.#headers.get(name)+', '+value:value);}\n  getAllResponseHe" \
    "aders(){if(this.readyState<2||this.#raw==null)return '';const out=[];\n    for(co" \
    "nst line of String(this.#raw).split(/\\r?\\n/)){const i=line.indexOf(':');if(i>0){" \
    "\n      out.push(line.slice(0,i).trim().toLowerCase()+': '+line.slice(i+1).trim()" \
    ");}}\n    return out.length?out.join('\\r\\n')+'\\r\\n':'';}\n  getResponseHeader(name" \
    "){name=String(name).toLowerCase();const all=this.getAllResponseHeaders();\n    fo" \
    "r(const line of all.split('\\r\\n')){const i=line.indexOf(':');if(i>0&&line.slice(" \
    "0,i)===name)return line.slice(i+1).trim();}return null;}\n  abort(){if(!this.#pen" \
    "ding)return;const version=++this.#version;\n    this.#pending.cancel();this.#pend" \
    "ing=null;this.status=0;this.responseText='';this.response=null;this.#change(4);\n" \
    "    if(version===this.#version){this.#event('abort');if(version===this.#version)" \
    "this.readyState=0;}}\n  send(body=null){if(this.readyState!==1||this.#sent)throw " \
    "new Error('InvalidStateError');\n    this.#sent=true;const version=this.#version;" \
    "\n    let payload=body, headers=encodeHeaders(this.#headers);\n    if(typeof FormD" \
    "ata!=='undefined'&&body instanceof FormData){const built=buildMultipart(body);pa" \
    "yload=built.body;\n      headers=headers?headers+'\\nContent-Type: '+built.content" \
    "Type:'Content-Type: '+built.contentType;}\n    else if(payload!=null)payload=Stri" \
    "ng(payload);\n    const fail=()=>{if(version!==this.#version)return;this.#pending" \
    "=null;this.status=0;this.responseText='';this.response=null;this.#change(4);\n   " \
    "   if(version===this.#version)this.#event('error');};\n    let pending;try{pendin" \
    "g=start(this.#url,this.#method,this.#method==='GET'||payload==null?null:payload," \
    "headers,this.withCredentials?2:0);}\n    catch(e){Promise.reject(e).catch(fail);r" \
    "eturn;}\n    this.#pending=pending;pending.then(data=>{if(version!==this.#version" \
    ")return;this.#pending=null;this.status=data.status;this.statusText=statusText(da" \
    "ta.status);this.#raw=data.headers;this.responseURL=data.url;\n      this.#change(" \
    "2);\n      if(version!==this.#version)return;this.responseText=data.body;\n      t" \
    "his.response=this.responseType==='arraybuffer'?new Uint8Array(data.bytes):data.b" \
    "ody;\n      this.#change(3);\n      if(version!==this.#version)return;this.#change" \
    "(4);if(version===this.#version){this.#event('load');this.#event('loadend');}},fa" \
    "il);}\n}\nglobalThis.XMLHttpRequest=XMLHttpRequest;})(globalThis.__startFetch,glob" \
    "alThis.__fetchParseJSON);"

#endif
