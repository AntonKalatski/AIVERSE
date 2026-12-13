type Reply={url?:string;pending?:boolean};
type Entry={url?:string;state:'loading'|'pending'|'done';finished?:boolean};

/** Coalesce fields and tiles. A model render completes asynchronously, and a quiet
 * viewport can delay notification even when the PNG is already on disk. */
export function createThumbnailCache(read:(path:string)=>Promise<Reply>,notify:(path:string)=>void,
  later:(check:()=>void)=>void=check=>{setTimeout(check,1200)}){
  const entries=new Map<string,Entry>();
  async function request(path:string,reason:'initial'|'check'|'finished'){
    const entry:Entry={state:'loading'};
    entries.set(path,entry);
    const result=await read(path).catch(():Reply=>({}));
    if(entries.get(path)!==entry)return; // The project or the file changed during the read.
    if(result.pending&&!result.url&&reason!=='finished'){
      entry.state='pending';
      if(entry.finished)void request(path,'finished');
      else if(reason==='initial')later(()=>{
        if(entries.get(path)===entry&&entry.state==='pending')void request(path,'check');
      });
      return;
    }
    entry.state='done';
    entry.url=result.url;
    notify(path);
  }
  return {
    load(path:string){if(!entries.has(path))void request(path,'initial')},
    finished(path:string){
      const entry=entries.get(path);
      if(entry?.state==='pending')void request(path,'finished');
      else if(entry?.state==='loading')entry.finished=true;
    },
    url:(path:string)=>entries.get(path)?.url,
    clear:()=>entries.clear()
  };
}
