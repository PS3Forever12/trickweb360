#ifndef TRICK_FETCH_BOOTSTRAP_H
#define TRICK_FETCH_BOOTSTRAP_H

/* Evaluated in the document runtime. Only the closure can call the native queue. */
#define FETCH_BOOTSTRAP \
    "(start=>{" \
    "if(typeof start!=='function')return;" \
    "delete globalThis.__startFetch;" \
    "class Response{" \
    "  #body; bodyUsed=false;" \
    "  constructor(data){this.status=data.status;this.ok=data.status>=200&&data.status<300;" \
    "    this.url=data.url;this.#body=data.body;}" \
    "  async text(){if(this.bodyUsed)throw new TypeError('Body already read');" \
    "    this.bodyUsed=true;return this.#body;}" \
    "}" \
    "globalThis.Response=Response;" \
    "globalThis.fetch=async (url,options={})=>{" \
    "  const method=String(options.method??'GET').toUpperCase();" \
    "  try{return new Response(await start(String(url),method,options.body==null?null:String(options.body)));}" \
    "  catch(e){throw new TypeError(String(e));}" \
    "};" \
    "})(globalThis.__startFetch);"

#endif
