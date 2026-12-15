/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TRICK_PAGE_DOM_BOOTSTRAP_H
#define TRICK_PAGE_DOM_BOOTSTRAP_H

#define PAGE_DOM_BOOTSTRAP \
    "const wrappers=new Map(), listeners=new WeakMap(), eventState=new WeakMap();\n" \
    "const domStats=new Map();\n" \
    "let domDepth=0;\n" \
    "function domUse(name){domStats.set(name,(domStats.get(name)||0)+1);}\n" \
    "function domHit(name,fn,self,args){\n" \
    "if(domDepth===0)domUse(name);domDepth++;\n" \
    "try{return fn.apply(self,args);}finally{domDepth--;}\n" \
    "}\n" \
    "function countObject(obj,prefix){\n" \
    "for(const key of Object.keys(obj)){\n" \
    "const d=Object.getOwnPropertyDescriptor(obj,key);if(!d)continue;\n" \
    "const name=prefix?prefix+'.'+key:key;\n" \
    "if(typeof d.value==='function'){\n" \
    "const fn=d.value;\n" \
    "d.value=function(...args){return domHit(name,fn,this,args);};\n" \
    "Object.defineProperty(obj,key,d);\n" \
    "}else if(d.get||d.set){\n" \
    "const g=d.get,s=d.set;\n" \
    "if(g)d.get=function(){return domHit(name,g,this,[]);};\n" \
    "if(s)d.set=function(v){return domHit(name,s,this,[v]);};\n" \
    "Object.defineProperty(obj,key,d);\n" \
    "}\n" \
    "}\n" \
    "return obj;\n" \
    "}\n" \
    "function countProps(obj,names){\n" \
    "for(const key of names){\n" \
    "const d=Object.getOwnPropertyDescriptor(obj,key);if(!d)continue;\n" \
    "if(d.get){const g=d.get;d.get=function(){return domHit(key,g,this,[]);};}\n" \
    "if(d.set){const s=d.set;d.set=function(v){return domHit(key,s,this,[v]);};}\n" \
    "Object.defineProperty(obj,key,d);\n" \
    "}\n" \
    "return obj;\n" \
    "}\n" \
    "const records=new Map();\n" \
    "let notifyPending=false;\n" \
    "const eventClock=Date.now();\n" \
    "const formDataStore=new WeakMap();\n" \
    "class FormData{\n" \
    "constructor(form){\n" \
    "const list=[];formDataStore.set(this,list);\n" \
    "if(form!==undefined&&form!==null){\n" \
    "if(!keys.has(form))throw new TypeError('Expected a form element');\n" \
    "const pairs=tree(24,keys.get(form));\n" \
    "if(Array.isArray(pairs))for(const pair of pairs)list.push([String(pair[0]),String(pair[1])]);\n" \
    "}}\n" \
    "append(name,value){formDataStore.get(this).push([String(name),String(value)]);}\n" \
    "get(name){name=String(name);for(const [k,v] of formDataStore.get(this))if(k===name)return v;return null;}\n" \
    "getAll(name){name=String(name);const out=[];for(const [k,v] of formDataStore.get(this))if(k===name)out.push(v);return out;}\n" \
    "has(name){name=String(name);return formDataStore.get(this).some(([k])=>k===name);}\n" \
    "delete(name){name=String(name);const list=formDataStore.get(this);for(let i=list.length-1;i>=0;--i)if(list[i][0]===name)list.splice(i,1);}\n" \
    "set(name,value){name=String(name);value=String(value);const list=formDataStore.get(this);let first=-1;\n" \
    "for(let i=list.length-1;i>=0;--i)if(list[i][0]===name){if(first>=0)list.splice(first,1);first=i;}\n" \
    "if(first>=0)list[first][1]=value;else list.push([name,value]);}\n" \
    "entries(){return formDataStore.get(this).map(([k,v])=>[k,v])[Symbol.iterator]();}\n" \
    "keys(){return formDataStore.get(this).map(([k])=>k)[Symbol.iterator]();}\n" \
    "values(){return formDataStore.get(this).map(([,v])=>v)[Symbol.iterator]();}\n" \
    "forEach(cb,thisArg){for(const [k,v] of formDataStore.get(this))cb.call(thisArg,v,k,this);}\n" \
    "[Symbol.iterator](){return this.entries();}\n" \
    "}\n" \
    "class Event {\n" \
    "  constructor(type,options={}){\n" \
    "    eventState.set(this,{\n" \
    "      type:String(type),bubbles:!!options.bubbles,cancelable:!!options.cancelable,composed:!!options.composed,\n" \
    "      timeStamp:Date.now()-eventClock,target:null,currentTarget:null,phase:0,path:[],\n" \
    "      trusted:false,stop:false,immediate:false,canceled:false,passive:false,active:false\n" \
    "    });\n" \
    "  }\n" \
    "  get type(){return eventState.get(this).type;}\n" \
    "  get bubbles(){return eventState.get(this).bubbles;}\n" \
    "  get cancelable(){return eventState.get(this).cancelable;}\n" \
    "  get composed(){return eventState.get(this).composed;}\n" \
    "  get target(){return eventState.get(this).target;}\n" \
    "  get srcElement(){return this.target;}\n" \
    "  get currentTarget(){return eventState.get(this).currentTarget;}\n" \
    "  get eventPhase(){return eventState.get(this).phase;}\n" \
    "  get timeStamp(){return eventState.get(this).timeStamp;}\n" \
    "  get isTrusted(){return eventState.get(this).trusted;}\n" \
    "  get defaultPrevented(){return eventState.get(this).canceled;}\n" \
    "  get cancelBubble(){return eventState.get(this).stop;}\n" \
    "  set cancelBubble(value){if(value)this.stopPropagation();}\n" \
    "  get returnValue(){return !this.defaultPrevented;}\n" \
    "  set returnValue(value){if(!value)this.preventDefault();}\n" \
    "  composedPath(){return eventState.get(this).path.slice();}\n" \
    "  preventDefault(){const s=eventState.get(this);if(s.cancelable&&!s.passive)s.canceled=true;}\n" \
    "  stopPropagation(){eventState.get(this).stop=true;}\n" \
    "  stopImmediatePropagation(){const s=eventState.get(this);s.stop=s.immediate=true;}\n" \
    "  initEvent(type,bubbles=false,cancelable=false){\n" \
    "    const s=eventState.get(this);\n" \
    "    if(!s.active)Object.assign(s,{type:String(type),bubbles:!!bubbles,cancelable:!!cancelable,\n" \
    "      target:null,stop:false,immediate:false,canceled:false,trusted:false});\n" \
    "  }\n" \
    "}\n" \
    "Object.assign(Event,{NONE:0,CAPTURING_PHASE:1,AT_TARGET:2,BUBBLING_PHASE:3});\n" \
    "Object.assign(Event.prototype,Event);\n" \
    "const details=new WeakMap();\n" \
    "class CustomEvent extends Event {\n" \
    "  constructor(type,options={}){super(type,options);details.set(this,options.detail??null);}\n" \
    "  get detail(){return details.get(this);}\n" \
    "  initCustomEvent(type,bubbles,cancelable,detail){\n" \
    "    if(!eventState.get(this).active){this.initEvent(type,bubbles,cancelable);details.set(this,detail);}\n" \
    "  }\n" \
    "}\n" \
    "const handlers=new WeakMap();\n" \
    "const handlerTypes=['click','input','change','submit','invalid','keydown','keyup','focus','blur',\n" \
    "  'focusin','focusout','pointerdown','pointerup','mousedown','mouseup','load','error','reset','readystatechange'];\n" \
    "function handlerSlot(target,type){\n" \
    "  let map=handlers.get(target);\n" \
    "  if(!map){map=new Map();handlers.set(target,map);}\n" \
    "  return map;\n" \
    "}\n" \
    "function setHandler(target,type,value,content){\n" \
    "  const map=handlerSlot(target,type);\n" \
    "  let slot=map.get(type);\n" \
    "  if(slot&&slot.registered){\n" \
    "    if(typeof value==='function'){slot.value=value;slot.content=content;return;}\n" \
    "    removeListener.call(target,type,slot.listener,false);\n" \
    "  }\n" \
    "  slot={value:typeof value==='function'?value:null,content,registered:false,listener:null};\n" \
    "  map.set(type,slot);\n" \
    "  if(slot.value){\n" \
    "    slot.listener=function(event){if(slot.value.call(this,event)===false)event.preventDefault();};\n" \
    "    addListener.call(target,type,slot.listener,false,true);\n" \
    "    slot.registered=true;\n" \
    "  }\n" \
    "}\n" \
    "function syncHandler(target,type){\n" \
    "  if(!handlerTypes.includes(type)||typeof target.getAttribute!=='function')return;\n" \
    "  const source=target.getAttribute('on'+type);\n" \
    "  const old=handlers.get(target)?.get(type);\n" \
    "  if(old&&old.content===source)return;\n" \
    "  // A property assignment overrides the content attribute until that attribute changes.\n" \
    "  if(old?.content===undefined&&old?.override===source)return;\n" \
    "  let fn=null;\n" \
    "  if(source!==null)try{fn=Function('event',source);}catch(error){console.error(error);}\n" \
    "  setHandler(target,type,fn,source);\n" \
    "}\n" \
    "const handlerDescriptors=Object.fromEntries(handlerTypes.map(type=>['on'+type,{\n" \
    "  configurable:true,\n" \
    "  get(){syncHandler(this,type);return handlers.get(this)?.get(type)?.value??null;},\n" \
    "  set(fn){\n" \
    "    syncHandler(this,type);\n" \
    "    setHandler(this,type,fn,undefined);\n" \
    "    handlerSlot(this,type).get(type).override=this.getAttribute?.('on'+type)??null;\n" \
    "  }\n" \
    "}]));\n" \
    "const elementEventHandlers=Object.defineProperties({},handlerDescriptors);\n" \
    "function installHandlers(target){return Object.defineProperties(target,handlerDescriptors);}\n" \
    "let listenerCount=0;\n" \
    "function addListener(type,fn,options,internal=false){\n" \
    "if(typeof fn!=='function'&&!(fn&&typeof fn==='object'))return;\n" \
    "type=String(type);\n" \
    "if(!internal)syncHandler(this,type);\n" \
    "const capture=typeof options==='boolean'?options:!!options?.capture;\n" \
    "const signal=typeof options==='object'?options?.signal:null;\n" \
    "if(signal?.aborted)return;\n" \
    "let list=listeners.get(this);\n" \
    "if(!list){list=[];listeners.set(this,list);}\n" \
    "if(list.some(x=>x.type===type&&x.fn===fn&&x.capture===capture))return;\n" \
    "if(listenerCount>=128)throw new RangeError('Event listener budget exceeded');\n" \
    "const entry={type,fn,capture,once:!!options?.once,passive:!!options?.passive,signal,abort:null};\n" \
    "if(signal){\n" \
    "entry.abort=()=>removeListener.call(this,type,fn,capture);\n" \
    "signal.addEventListener('abort',entry.abort,{once:true});\n" \
    "}\n" \
    "list.push(entry);listenerCount++;\n" \
    "}\n" \
    "function removeListener(type,fn,options){\n" \
    "const capture=typeof options==='boolean'?options:!!options?.capture;\n" \
    "const list=listeners.get(this);\n" \
    "const at=list?.findIndex(x=>x.type===String(type)&&x.fn===fn&&x.capture===capture)?? -1;\n" \
    "if(at<0)return;\n" \
    "const [entry]=list.splice(at,1);\n" \
    "if(entry.signal)entry.signal.removeEventListener('abort',entry.abort);\n" \
    "listenerCount--;\n" \
    "}\n" \
    "function invoke(target,event,capture,phase){\n" \
    "const s=eventState.get(event), list=listeners.get(target);\n" \
    "s.currentTarget=target;s.phase=phase;\n" \
    "for(const entry of list?.slice()??[]){\n" \
    "if(s.immediate)break;\n" \
    "if(entry.type!==event.type||entry.capture!==capture||!list.includes(entry))continue;\n" \
    "if(entry.once)removeListener.call(target,event.type,entry.fn,capture);\n" \
    "s.passive=entry.passive;\n" \
    "try{\n" \
    "if(typeof entry.fn==='function')entry.fn.call(target,event);\n" \
    "else entry.fn.handleEvent?.(event);\n" \
    "}catch(error){console.error(error);}\n" \
    "finally{s.passive=false;}\n" \
    "}\n" \
    "}\n" \
    "function dispatch(path,event,trusted=false){\n" \
    "const s=eventState.get(event);\n" \
    "if(!s||s.active||!s.type)throw new TypeError('Invalid event');\n" \
    "for(const target of path)syncHandler(target,s.type);\n" \
    "s.active=true;s.target=path[0];s.path=path;s.trusted=trusted;\n" \
    "try{\n" \
    "for(let i=path.length-1;i>0&&!s.stop;i--)invoke(path[i],event,true,1);\n" \
    "if(!s.stop){\n" \
    "invoke(path[0],event,true,2);\n" \
    "if(!s.immediate)invoke(path[0],event,false,2);\n" \
    "}\n" \
    "if(event.bubbles)for(let i=1;i<path.length&&!s.stop;i++)invoke(path[i],event,false,3);\n" \
    "}finally{\n" \
    "s.active=s.stop=s.immediate=false;\n" \
    "s.currentTarget=null;s.phase=0;s.path=[];\n" \
    "}\n" \
    "return !s.canceled;\n" \
    "}\n" \
    "const keys=new WeakMap();\n" \
    "function eventPath(target){\n" \
    "if(target===globalThis)return [target];\n" \
    "if(target===document)return [document,globalThis];\n" \
    "const path=[];\n" \
    "for(let n=target;n;n=n.parentNode)path.push(n);\n" \
    "if(path[path.length-1]===document.documentElement)path.push(document,globalThis);\n" \
    "return path;\n" \
    "}\n" \
    "const eventMethods={\n" \
    "addEventListener:addListener,removeEventListener:removeListener,\n" \
    "dispatchEvent(event){return dispatch(eventPath(this),event);}\n" \
    "};\n" \
    "class EventTarget {\n" \
    "addEventListener(...args){return addListener.apply(this,args);}\n" \
    "removeEventListener(...args){return removeListener.apply(this,args);}\n" \
    "dispatchEvent(event){return dispatch([this],event);}\n" \
    "}\n" \
    "function deliverMutations(){\n" \
    "notifyPending=false;\n" \
    "for(const [observer,state] of [...records]){\n" \
    "const batch=observer.takeRecords();\n" \
    "if(batch.length)try{state.callback(batch,observer);}catch(error){console.error(error);}\n" \
    "}\n" \
    "}\n" \
    "function mutation(type,target,details={}){\n" \
    "if(!records.size)return;\n" \
    "for(const state of records.values()){\n" \
    "const registration=state.targets.find(({node,options:o})=>\n" \
    "(target===node||(o.subtree&&node.contains(target)))&&o[type]&&\n" \
    "(type!=='attributes'||!o.attributeFilter||o.attributeFilter.includes(details.attributeName)));\n" \
    "if(!registration||state.queue.length>=128)continue;\n" \
    "const o=registration.options;\n" \
    "state.queue.push({type,target,addedNodes:[],removedNodes:[],attributeName:null,\n" \
    "attributeNamespace:null,previousSibling:null,nextSibling:null,...details,\n" \
    "oldValue:(type==='attributes'&&o.attributeOldValue)||(type==='characterData'&&o.characterDataOldValue)?\n" \
    "details.oldValue??null:null});\n" \
    "if(!notifyPending){notifyPending=true;Promise.resolve().then(deliverMutations);}\n" \
    "}\n" \
    "}\n" \
    "class MutationObserver{\n" \
    "#state;\n" \
    "constructor(callback){\n" \
    "if(typeof callback!=='function')throw new TypeError('Expected observer callback');\n" \
    "this.#state={callback,targets:[],queue:[]};\n" \
    "}\n" \
    "observe(target,options){\n" \
    "if(!keys.has(target))throw new TypeError('Expected a DOM node');\n" \
    "const o={...options};\n" \
    "if(o.attributes===undefined&&(o.attributeFilter!==undefined||o.attributeOldValue!==undefined))o.attributes=true;\n" \
    "if(o.characterData===undefined&&o.characterDataOldValue!==undefined)o.characterData=true;\n" \
    "if(!(o.attributes||o.characterData||o.childList)||\n" \
    "(!o.attributes&&(o.attributeOldValue||o.attributeFilter))||(!o.characterData&&o.characterDataOldValue))\n" \
    "throw new TypeError('Invalid observer options');\n" \
    "if(o.attributeFilter)o.attributeFilter=Array.from(o.attributeFilter,String);\n" \
    "if(!records.has(this)&&records.size>=32)throw new RangeError('Observer budget exceeded');\n" \
    "const list=this.#state.targets, existing=list.findIndex(entry=>entry.node===target);\n" \
    "if(existing<0&&list.length>=32)throw new RangeError('Observer target budget exceeded');\n" \
    "if(existing<0)list.push({node:target,options:o});else list[existing]={node:target,options:o};\n" \
    "records.set(this,this.#state);\n" \
    "}\n" \
    "disconnect(){this.#state.targets=[];this.#state.queue=[];records.delete(this);}\n" \
    "takeRecords(){const queue=this.#state.queue;this.#state.queue=[];return queue;}\n" \
    "}\n" \
    "function cssIdent(value){\n" \
    "return Array.from(value,c=>String.fromCharCode(92)+c.codePointAt(0).toString(16)+' ').join('');\n" \
    "}\n" \
    "function byClass(root,value){\n" \
    "const tokens=String(value).trim().split(/\\s+/).filter(Boolean);\n" \
    "return tokens.length?root.querySelectorAll(tokens.map(x=>'.'+cssIdent(x)).join('')):[];\n" \
    "}\n" \
    "function byTag(root,value){\n" \
    "const name=String(value).toLowerCase();\n" \
    "return name?root.querySelectorAll(name==='*'?'*':cssIdent(name)):[];\n" \
    "}\n" \
    "function nativeStorage(api){\n" \
    "return Object.freeze({\n" \
    "get length(){return api.length();},\n" \
    "key(i){const value=api.key(Number(i)>>>0);return value??null;},\n" \
    "getItem(k){const value=api.get(String(k));return value??null;},\n" \
    "setItem(k,v){const status=api.set(String(k),String(v));\n" \
    "if(status===1){const error=new Error('Storage quota exceeded');error.name='QuotaExceededError';throw error;}},\n" \
    "removeItem(k){api.remove(String(k));},clear(){api.clear();}\n" \
    "});\n" \
    "}\n" \
    "function installBrowserGlobals(){\n" \
    "function url(raw){\n" \
    "const protocol=raw.protocol?raw.protocol+':':'';\n" \
    "const host=raw.hostname+(raw.port?':'+raw.port:'');\n" \
    "return Object.freeze({...raw,protocol,host,search:raw.search?'?'+raw.search:'',\n" \
    "hash:raw.hash?'#'+raw.hash:'',origin:host?protocol+'//'+host:'null'});\n" \
    "}\n" \
    "let address=url(tree(14,null)), state=null;\n" \
    "Object.defineProperty(globalThis,'location',{get:()=>address});\n" \
    "function remember(value,unused,next){\n" \
    "if(next!=null){const candidate=url(tree(14,String(next),address.href));\n" \
    "if(candidate.origin!==address.origin)throw new TypeError('Cross-origin history URL');\n" \
    "address=candidate;}\n" \
    "state=value;\n" \
    "}\n" \
    "globalThis.history=Object.freeze({get state(){return state;},pushState:remember,replaceState:remember});\n" \
    "globalThis.localStorage=nativeStorage(localStorageApi);globalThis.sessionStorage=nativeStorage(sessionStorageApi);\n" \
    "globalThis.alert=()=>{tree(15,0);};\n" \
    "globalThis.confirm=()=>{tree(15,1);return false;};\n" \
    "globalThis.prompt=()=>{tree(15,2);return null;};\n" \
    "}\n" \
    "let readyState='loading';\n" \
    "const cookies=new Map();\n" \
    "function readCookie(){return Array.from(cookies,([name,value])=>name+'='+value).join('; ');}\n" \
    "function writeCookie(value){\n" \
    "const pair=String(value).split(';',1)[0], separator=pair.indexOf('=');\n" \
    "if(separator<1||pair.length>4096)return;\n" \
    "const name=pair.slice(0,separator).trim(), text=pair.slice(separator+1).trim();\n" \
    "if(!name||[...name].some(c=>c.charCodeAt(0)<=32||c.charCodeAt(0)>=127||c===',')||\n" \
    "   [...text].some(c=>c.charCodeAt(0)<32||c.charCodeAt(0)===127))return;\n" \
    "if(cookies.has(name)||cookies.size<64)cookies.set(name,text);\n" \
    "}\n" \
    "function adjacent(target,position,value,html){\n" \
    "const index=['beforebegin','afterbegin','beforeend','afterend'].indexOf(String(position).toLowerCase());\n" \
    "if(index<0)throw new SyntaxError('Invalid adjacent insertion position');\n" \
    "const text=String(value);\n" \
    "if(!records.size){tree(17,keys.get(target),index,text,html);return;}\n" \
    "const parent=index===0||index===3?target.parentNode:target;\n" \
    "const previous=index===0?target.previousSibling:index===1?null:index===2?target.lastChild:target;\n" \
    "const next=index===0?target:index===1?target.firstChild:index===2?null:target.nextSibling;\n" \
    "tree(17,keys.get(target),index,text,html);\n" \
    "if(parent){\n" \
    "const addedNodes=[];\n" \
    "for(let n=previous?previous.nextSibling:parent.firstChild;n&&n!==next;n=n.nextSibling)addedNodes.push(n);\n" \
    "if(addedNodes.length)mutation('childList',parent,{addedNodes,previousSibling:previous,nextSibling:next});\n" \
    "}\n" \
    "}\n" \
    "function wrap(key){\n" \
    "if(key==null)return null;\n" \
    "if(wrappers.has(key))return wrappers.get(key);\n" \
    "const tag=tree(7,key);\n" \
    "const obj=Object.setPrototypeOf(elementWrapper(key),elementEventHandlers);\n" \
    "keys.set(obj,key);wrappers.set(key,obj);\n" \
    "const childList=()=>tree(4,key).map(wrap);\n" \
    "const siblings=()=>obj.parentNode?.childNodes??[];\n" \
    "function insert(child,before){\n" \
    "if(!keys.has(child)||(before!==null&&!keys.has(before)))throw new TypeError('Expected DOM node');\n" \
    "const addedNodes=records.size?(child.nodeType===11?child.childNodes:[child]):[];\n" \
    "const previous=records.size?child.parentNode:null;\n" \
    "const oldPrev=previous?child.previousSibling:null, oldNext=previous?child.nextSibling:null;\n" \
    "tree(5,key,keys.get(child),before===null?null:keys.get(before));\n" \
    "if(previous)mutation('childList',previous,{removedNodes:[child],previousSibling:oldPrev,nextSibling:oldNext});\n" \
    "if(addedNodes.length)mutation('childList',obj,{addedNodes,previousSibling:addedNodes[0].previousSibling,nextSibling:addedNodes.at(-1).nextSibling});\n" \
    "return child;\n" \
    "}\n" \
    "const elementMethods={\n" \
    "appendChild(child){return insert(child,null);},\n" \
    "insertBefore(child,before){return insert(child,before??null);},\n" \
    "removeChild(child){\n" \
    "if(!keys.has(child))throw new TypeError('Expected DOM node');\n" \
    "const prev=records.size?child.previousSibling:null,next=records.size?child.nextSibling:null;\n" \
    "tree(6,key,keys.get(child));\n" \
    "mutation('childList',obj,{removedNodes:[child],previousSibling:prev,nextSibling:next});return child;\n" \
    "},\n" \
    "replaceChild(child,old){if(child!==old){insert(child,old);obj.removeChild(old);}return old;},\n" \
    "append(...values){for(const value of values)obj.appendChild(keys.has(value)?value:document.createTextNode(String(value)));},\n" \
    "prepend(...values){const seen=new Set();for(let i=values.length-1;i>=0;--i){\n" \
    "const value=values[i],child=keys.has(value)?value:document.createTextNode(String(value));\n" \
    "if(seen.has(child))continue;seen.add(child);const before=obj.firstChild;if(child!==before)insert(child,before);}},\n" \
    "insertAdjacentHTML(position,html){adjacent(obj,position,html,true);},\n" \
    "insertAdjacentText(position,text){adjacent(obj,position,text,false);},\n" \
    "cloneNode(deep=false){return wrap(tree(11,key,!!deep));},\n" \
    "getElementsByClassName(value){return byClass(obj,value);},\n" \
    "getElementsByTagName(value){return byTag(obj,value);},\n" \
    "matches(value){return tree(12,key,String(value));},\n" \
    "closest(value){for(let n=obj;n;n=n.parentElement)if(n.matches(value))return n;return null;},\n" \
    "remove(){obj.parentNode?.removeChild(obj);},\n" \
    "contains(child){for(let n=child;keys.has(n);n=n.parentNode)if(n===obj)return true;return false;},\n" \
    "querySelectorAll(selector){return (tree(8,key,String(selector))??[]).map(wrap);},\n" \
    "querySelector(selector){return wrap(tree(8,key,String(selector),true)[0]);},\n" \
    "getBoundingClientRect(){\n" \
    "const r=tree(22,key);const x=r?r[0]:0,y=r?r[1]:0,w=r?r[2]:0,h=r?r[3]:0;\n" \
    "return {x,y,width:w,height:h,top:y,left:x,right:x+w,bottom:y+h,\n" \
    "toJSON(){return {x,y,width:w,height:h,top:y,left:x,right:x+w,bottom:y+h};}};\n" \
    "}\n" \
    "};\n" \
    "countObject(elementMethods);Object.assign(obj,eventMethods,elementMethods);\n" \
    "if(tag==='FORM')Object.defineProperties(obj,{\n" \
    "elements:{get:()=>{\n" \
    "const list=tree(18,key).map(wrap);\n" \
    "const namedItem=name=>{name=String(name);return name?list.find(n=>n.id===name||n.getAttribute('name')===name)??null:null;};\n" \
    "Object.defineProperties(list,{item:{value:i=>list[i]??null},namedItem:{value:namedItem}});\n" \
    "return new Proxy(list,{get:(target,name)=>name in target?target[name]:typeof name==='string'?namedItem(name)??undefined:undefined});\n" \
    "}},\n" \
    "submit:{value:()=>tree(19,key)},\n" \
    "requestSubmit:{value:submitter=>{\n" \
    "if(submitter!==undefined&&submitter!==null&&!keys.has(submitter))\n" \
    "throw new TypeError('Expected a form control');\n" \
    "if(!obj.reportValidity()){tree(23,key,submitter?keys.get(submitter):null);return;}\n" \
    "const event=new Event('submit',{bubbles:true,cancelable:true});\n" \
    "if(submitter)event.submitter=submitter;\n" \
    "if(!dispatch(eventPath(obj),event,true)){tree(23,key,submitter?keys.get(submitter):null);return;}\n" \
    "tree(19,key,submitter?keys.get(submitter):null);\n" \
    "}},\n" \
    "reset:{value:()=>{if(dispatch(eventPath(obj),new Event('reset',{bubbles:true,cancelable:true})))tree(20,key);}}\n" \
    "});\n" \
    "Object.defineProperties(obj,{\n" \
    "nodeName:{value:tag},tagName:{value:tag?.startsWith('#')?undefined:tag},\n" \
    "nodeType:{value:tag==='#text'?3:tag==='#comment'?8:tag==='#document-fragment'?11:1},\n" \
    "parentNode:{get:()=>wrap(tree(3,key))},\n" \
    "parentElement:{get:()=>{const p=obj.parentNode;return p?.nodeType===1?p:null;}},\n" \
    "childNodes:{get:childList},children:{get:()=>childList().filter(n=>n.nodeType===1)},\n" \
    "innerText:{get:()=>obj.textContent,set:value=>{obj.textContent=value;}},\n" \
    "dataset:{value:new Proxy(Object.create(null),{\n" \
    "get(_,key){if(typeof key!=='string')return undefined;domUse('dataset.get');\n" \
    "return obj.getAttribute('data-'+key.replace(/[A-Z]/g,c=>'-'+c.toLowerCase()))??undefined;},\n" \
    "set(_,key,value){if(typeof key!=='string'||/-[a-z]/.test(key))return false;domUse('dataset.set');\n" \
    "obj.setAttribute('data-'+key.replace(/[A-Z]/g,c=>'-'+c.toLowerCase()),value);return true;},\n" \
    "deleteProperty(_,key){if(typeof key!=='string')return false;domUse('dataset.delete');\n" \
    "obj.removeAttribute('data-'+key.replace(/[A-Z]/g,c=>'-'+c.toLowerCase()));return true;}\n" \
    "})},\n" \
    "innerHTML:{get:()=>{domUse('innerHTML');return tree(10,key);},set:value=>{\n" \
    "domUse('innerHTML');\n" \
    "const watched=records.size>0, removedNodes=watched?childList():[];\n" \
    "tree(10,key,String(value ?? ''));\n" \
    "if(watched)mutation('childList',obj,{removedNodes,addedNodes:childList()});}},\n" \
    "firstChild:{get:()=>childList()[0]??null},lastChild:{get:()=>childList().at(-1)??null},\n" \
    "previousSibling:{get:()=>{const list=siblings();return list[list.indexOf(obj)-1]??null;}},\n" \
    "nextSibling:{get:()=>{const list=siblings();return list[list.indexOf(obj)+1]??null;}},\n" \
    "isConnected:{get:()=>document.documentElement?.contains(obj)??false},\n" \
    "id:{get:()=>obj.getAttribute('id')?? '',set:v=>obj.setAttribute('id',v)},\n" \
    "nodeValue:{get:()=>obj.nodeType===3?obj.textContent:null,set:v=>{if(obj.nodeType===3)obj.textContent=v?? '';}},\n" \
    "data:{get:()=>obj.nodeType===3?obj.textContent:undefined,set:v=>{if(obj.nodeType===3)obj.textContent=String(v);}}\n" \
    "});\n" \
    "return obj;\n" \
    "}\n" \
    "function node(key,selector){return wrap(tree(0,String(key),selector));}\n" \
    "function initializeDocument(){\n" \
    "globalThis.Event=Event;globalThis.CustomEvent=CustomEvent;globalThis.EventTarget=EventTarget;\n" \
    "globalThis.MutationObserver=MutationObserver;globalThis.FormData=FormData;\n" \
    "const documentMethods={\n" \
    "...eventMethods,\n" \
    "getElementById:id=>node(id,false),\n" \
    "querySelectorAll:selector=>tree(8,null,String(selector)).map(wrap),\n" \
    "querySelector:selector=>wrap(tree(8,null,String(selector),true)[0]),\n" \
    "createElement:tag=>wrap(tree(1,String(tag).toLowerCase())),\n" \
    "createTextNode:text=>wrap(tree(2,String(text))),\n" \
    "getElementsByClassName(value){return byClass(document,value);},\n" \
    "getElementsByTagName(value){return byTag(document,value);},\n" \
    "get head(){return node('head',true);},\n" \
    "get title(){return (this.head?.querySelector('title')?.textContent?? '').trim().replace(/\\s+/g,' ');},\n" \
    "set title(value){const head=this.head;if(!head)return;let title=head.querySelector('title');\n" \
    "if(!title){title=this.createElement('title');head.appendChild(title);}title.textContent=String(value);},\n" \
    "write(...values){tree(13,values.map(String).join(''));},\n" \
    "writeln(...values){tree(13,values.map(String).join('')+String.fromCharCode(10));},\n" \
    "createDocumentFragment(){return wrap(tree(16,null));},\n" \
    "get readyState(){return readyState;},\n" \
    "get cookie(){return readCookie();},\n" \
    "set cookie(value){writeCookie(value);},\n" \
    "get documentElement(){return wrap(tree(9,null));},\n" \
    "get body(){return node('body',true);},\n" \
    "get forms(){\n" \
    "const list=tree(8,null,'form').map(wrap);\n" \
    "const namedItem=name=>{name=String(name);return name?list.find(n=>n.id===name||n.getAttribute('name')===name)??null:null;};\n" \
    "Object.defineProperties(list,{item:{value:i=>list[i]??null},namedItem:{value:namedItem}});\n" \
    "return new Proxy(list,{get:(target,name)=>name in target?target[name]:typeof name==='string'?namedItem(name)??undefined:undefined});\n" \
    "}\n" \
    "};\n" \
    "countObject(documentMethods);globalThis.document=installHandlers(documentMethods);\n" \
    "Object.assign(globalThis,eventMethods);installHandlers(globalThis);installBrowserGlobals();\n" \
    "}\n" \
    "function nativeEvent(path,formChange,submitter,invalid){\n" \
    "if(path===null){readyState='complete';dispatch([document],new Event('readystatechange'),true);dispatch([document],new Event('load'),true);\n" \
    "dispatch([globalThis],new Event('load'),true);return false;}\n" \
    "if(path===undefined){readyState='interactive';dispatch([document],new Event('readystatechange'),true);dispatch([document,globalThis],new Event('DOMContentLoaded',{bubbles:true}),true);return false;}\n" \
    "const target=node('[data-xbw-node=\"'+path[0]+'\"]',true);\n" \
    "if(!target)return false;\n" \
    "const targets=eventPath(target);\n" \
    "let canceled=false;\n" \
    "for(const type of invalid?['invalid']:submitter?['submit']:formChange?['input','change']:['click']){\n" \
    "const event=new Event(type,{bubbles:!invalid,cancelable:!!submitter||invalid||type==='click'});\n" \
    "if(submitter)event.submitter=node('[data-xbw-node=\"'+submitter+'\"]',true);\n" \
    "if(!dispatch(targets,event,true))canceled=true;\n" \
    "}\n" \
    "return canceled;\n" \
    "}\n" \
    "nativeEvent.domStats=()=>Array.from(domStats);\n"

#endif
