// Modeling asset packs (docs/modeling-packages.md): pick models of the project, describe the pack (texts, licence,
// LOD, sources), export it as a package of the AIVERSE-PACKAGES catalog and, after an explicit confirmation in a
// dialog, publish it as a pull request. Everything goes through the MCP operations agents use (modeling_pack_save,
// modeling_pack_export, modeling_pack_publish); previews are real engine frames from modeling_preview.
import {useCallback,useEffect,useState} from 'react';
import {MODELING_CHANGED_EVENT,invoke} from '../bridge';
import {StudioAlert,StudioButton,StudioCheckbox,StudioDialog,StudioField,StudioInput,StudioSection,StudioSelect,StudioTextarea} from '../ui';
import './ModelingPackExport.css';

type Json=Record<string,unknown>;
type Plan={repo:string;target:string;branch:string;count:number;bytes:number;license:string;title:string;version:string;confirm:string;files:{path:string;bytes:number}[]};
const LICENSES=['MIT','CC0-1.0','CC-BY-4.0','Apache-2.0','BSD-2-Clause','BSD-3-Clause','Zlib','OFL-1.1'];
const isObject=(v:unknown):v is Json=>!!v&&typeof v==='object'&&!Array.isArray(v);
const list=(v:string)=>v.split(',').map(s=>s.trim()).filter(Boolean);
const size=(n:number)=>n>1048576?(n/1048576).toFixed(1)+' MB':Math.max(1,Math.round(n/1024))+' KB';
async function op(name:string,params:Json):Promise<Json>{
  const reply=await invoke('studio.op',{op:name,params});
  const result=reply.result;
  if(!isObject(result))throw new Error(name+': invalid reply');
  if(typeof result.error==='string')throw new Error(result.error);
  return result;
}
interface Form{id:string;version:string;title:string;titleRu:string;summary:string;summaryRu:string;description:string;license:string;authors:string;tags:string;models:string[];lod:boolean;sources:boolean}
const EMPTY:Form={id:'',version:'1.0.0',title:'',titleRu:'',summary:'',summaryRu:'',description:'',license:'MIT',authors:'',tags:'',models:[],lod:true,sources:true};
function toPack(f:Form):Json{
  const pack:Json={id:f.id,version:f.version,title:f.title,summary:f.summary,license:f.license,
    models:f.models.map(name=>({name})),includeSources:f.sources};
  if(f.titleRu)pack['title-ru']=f.titleRu;
  if(f.summaryRu)pack['summary-ru']=f.summaryRu;
  if(f.description)pack.description=f.description;
  if(list(f.authors).length)pack.authors=list(f.authors);
  if(list(f.tags).length)pack.tags=list(f.tags);
  if(!f.lod)pack.lod=false;
  return pack;
}
function fromPack(p:Json):Form{
  const s=(k:string)=>typeof p[k]==='string'?String(p[k]):'';
  const names=Array.isArray(p.models)?p.models.map(m=>isObject(m)?String(m.name??''):String(m)).filter(Boolean):[];
  return {id:s('id'),version:s('version')||'1.0.0',title:s('title'),titleRu:s('title-ru'),summary:s('summary'),summaryRu:s('summary-ru'),
    description:s('description'),license:s('license')||'MIT',authors:Array.isArray(p.authors)?p.authors.join(', '):'',
    tags:Array.isArray(p.tags)?p.tags.join(', '):'',models:names,lod:p.lod!==false,sources:p.includeSources!==false};
}

export default function ModelingPackExport({projectPath}:{projectPath:string}){
  const [models,setModels]=useState<string[]>([]);
  const [packs,setPacks]=useState<{id:string;exported:boolean}[]>([]);
  const [form,setForm]=useState<Form>(EMPTY);
  const [report,setReport]=useState<Json|null>(null);
  const [plan,setPlan]=useState<Plan|null>(null);
  const [published,setPublished]=useState<Json|null>(null);
  const [busy,setBusy]=useState('');
  const [error,setError]=useState('');
  const set=<K extends keyof Form>(k:K,v:Form[K])=>setForm(f=>({...f,[k]:v}));

  const refresh=useCallback(async()=>{
    const [m,p]=await Promise.all([op('modeling_list',{}),op('modeling_pack_list',{})]);
    setModels(Array.isArray(m.models)?m.models.map(String):[]);
    setPacks(Array.isArray(p.packs)?p.packs.filter(isObject).map(x=>({id:String(x.id??''),exported:!!x.exported})).filter(x=>x.id):[]);
  },[]);
  useEffect(()=>{if(projectPath)void refresh().catch(e=>setError(String(e)));},[projectPath,refresh]);
  // Models made or removed elsewhere in Studio (Workbench, generators, MCP) show up without remounting.
  useEffect(()=>{
    if(!projectPath)return;
    let timer=0;
    const changed=()=>{window.clearTimeout(timer);timer=window.setTimeout(()=>void refresh().catch(e=>setError(String(e))),250);};
    window.addEventListener(MODELING_CHANGED_EVENT,changed);window.addEventListener('focus',changed);
    return()=>{window.clearTimeout(timer);window.removeEventListener(MODELING_CHANGED_EVENT,changed);window.removeEventListener('focus',changed);};
  },[projectPath,refresh]);

  const run=async(label:string,work:()=>Promise<void>)=>{
    setBusy(label);setError('');
    try{await work();}catch(e){setError(e instanceof Error?e.message:String(e));}
    finally{setBusy('');}
  };
  const open=(id:string)=>run('Loading',async()=>{
    setReport(null);setPublished(null);
    if(!id){setForm(EMPTY);return;}
    const r=await op('modeling_pack_get',{id});
    setForm(fromPack(isObject(r.pack)?r.pack:{}));
  });
  const save=()=>run('Saving',async()=>{await op('modeling_pack_save',{pack:toPack(form)});await refresh();});
  // Export: save, then render every model with the engine preview so the catalog shows real frames.
  const exportPack=()=>run('Exporting',async()=>{
    await op('modeling_pack_save',{pack:toPack(form)});
    const previews:Json={};
    for(const name of form.models){
      try{
        const doc=await op('modeling_get',{name});
        const frame=await op('modeling_preview',{name,expectedRevision:doc.revision,clip:'',useGraph:false,yaw:.65,pitch:.4});
        if(typeof frame.png_base64==='string')previews[name]=frame.png_base64;
      }catch{/* no engine frame: the pack uses its offline thumbnail */}
    }
    setPublished(null);
    setReport(await op('modeling_pack_export',{id:form.id,previews}));
    await refresh();
  });
  const askPublish=()=>run('Checking',async()=>{
    const r=await op('modeling_pack_publish',{id:form.id});
    setPlan(r as unknown as Plan);
  });
  const publish=()=>{
    const token=plan?.confirm;
    setPlan(null);
    if(token)void run('Publishing',async()=>{setPublished(await op('modeling_pack_publish',{id:form.id,confirm:token}));});
  };
  const exported=packs.find(p=>p.id===form.id)?.exported??false;
  const valid=!!form.id&&!!form.title&&!!form.summary&&form.models.length>0;

  return <StudioSection title="Package catalog" className="modeling-pack">
    <p className="modeling-pack__hint">Export a set of models as an asset pack of the package catalog: GLB with LODs, previews, metadata, licence and editable sources. Publishing opens a pull request and always asks you first.</p>
    {error&&<StudioAlert tone="danger">{error}</StudioAlert>}
    <StudioField label="Pack" htmlFor="modeling-pack-open">
      <StudioSelect id="modeling-pack-open" value={packs.some(p=>p.id===form.id)?form.id:''} onChange={e=>void open(e.target.value)}>
        <option value="">New pack</option>
        {packs.map(p=><option key={p.id} value={p.id}>{p.id}{p.exported?' (exported)':''}</option>)}
      </StudioSelect>
    </StudioField>
    <div className="modeling-pack__grid">
      <StudioField label="Id" htmlFor="modeling-pack-id" hint="lowercase letters, digits, -"><StudioInput id="modeling-pack-id" value={form.id} onChange={e=>set('id',e.target.value.toLowerCase())}/></StudioField>
      <StudioField label="Version" htmlFor="modeling-pack-version"><StudioInput id="modeling-pack-version" value={form.version} onChange={e=>set('version',e.target.value)}/></StudioField>
      <StudioField label="Title" htmlFor="modeling-pack-title"><StudioInput id="modeling-pack-title" value={form.title} onChange={e=>set('title',e.target.value)}/></StudioField>
      <StudioField label="Title (Russian)" htmlFor="modeling-pack-title-ru"><StudioInput id="modeling-pack-title-ru" value={form.titleRu} onChange={e=>set('titleRu',e.target.value)}/></StudioField>
      <StudioField label="Summary" htmlFor="modeling-pack-summary" hint={form.summary.length+'/240'}><StudioInput id="modeling-pack-summary" maxLength={240} value={form.summary} onChange={e=>set('summary',e.target.value)}/></StudioField>
      <StudioField label="Summary (Russian)" htmlFor="modeling-pack-summary-ru" hint={form.summaryRu.length+'/240'}><StudioInput id="modeling-pack-summary-ru" maxLength={240} value={form.summaryRu} onChange={e=>set('summaryRu',e.target.value)}/></StudioField>
      <StudioField label="Licence" htmlFor="modeling-pack-license"><StudioSelect id="modeling-pack-license" value={form.license} onChange={e=>set('license',e.target.value)}>{LICENSES.map(l=><option key={l}>{l}</option>)}</StudioSelect></StudioField>
      <StudioField label="Authors" htmlFor="modeling-pack-authors" hint="comma separated"><StudioInput id="modeling-pack-authors" value={form.authors} onChange={e=>set('authors',e.target.value)}/></StudioField>
      <StudioField label="Tags" htmlFor="modeling-pack-tags" hint="comma separated"><StudioInput id="modeling-pack-tags" value={form.tags} onChange={e=>set('tags',e.target.value)}/></StudioField>
    </div>
    <StudioField label="Description" htmlFor="modeling-pack-description"><StudioTextarea id="modeling-pack-description" rows={2} value={form.description} onChange={e=>set('description',e.target.value)}/></StudioField>
    <fieldset className="modeling-pack__models"><legend>Models ({form.models.length} of {models.length})</legend>
      {models.length?models.map(m=><StudioCheckbox key={m} label={m} checked={form.models.includes(m)}
        onChange={e=>set('models',e.target.checked?[...form.models,m]:form.models.filter(x=>x!==m))}/>)
        :<p className="modeling-pack__hint">No model sources in models/source yet.</p>}
    </fieldset>
    <div className="modeling-pack__row">
      <StudioCheckbox label="LOD chain (2 levels) for models without their own" checked={form.lod} onChange={e=>set('lod',e.target.checked)}/>
      <StudioCheckbox label="Include editable sources" checked={form.sources} onChange={e=>set('sources',e.target.checked)}/>
    </div>
    <div className="modeling-pack__row">
      <StudioButton disabled={!valid||!!busy} onClick={()=>void save()}>Save</StudioButton>
      <StudioButton variant="primary" disabled={!valid||!!busy} loading={busy==='Exporting'} onClick={()=>void exportPack()}>Export pack</StudioButton>
      <StudioButton disabled={!exported||!!busy} loading={busy==='Checking'||busy==='Publishing'} onClick={()=>void askPublish()}>Publish to catalog…</StudioButton>
    </div>
    {report&&<StudioAlert tone="success" title={'Exported '+String(report.id)+' '+String(report.version)}>
      {String(report.models)} models, {String(report.triangles)} triangles, {String(report.files)} files, {size(Number(report.bytes))} in {String(report.path)}.
      Preview: {report.previewSource==='engine'?'engine frames':report.previewSource==='mixed'?'engine frames and offline thumbnails':'offline thumbnails'}.
      {Array.isArray(report.warnings)&&report.warnings.length>0&&<ul className="modeling-pack__warnings">{report.warnings.map(w=><li key={String(w)}>{String(w)}</li>)}</ul>}
    </StudioAlert>}
    {published&&<StudioAlert tone="success" title="Sent to the catalog">
      {typeof published.pullRequest==='string'&&published.pullRequest
        ?<>Pull request: <a href={published.pullRequest} target="_blank" rel="noreferrer">{published.pullRequest}</a>. The catalog owner accepts it with the label “accept”.</>
        :<>Branch {String(published.branch)} {published.pushed?'pushed':'committed locally'}.</>}
    </StudioAlert>}
    {plan&&<StudioDialog label="Publish asset pack" className="modeling-pack__dialog" onDismiss={()=>setPlan(null)}><div className="modeling-pack__card">
      <h3>Publish {plan.title} {plan.version}?</h3>
      <p>This opens a pull request to <b>{plan.repo}</b> with {plan.count} files ({size(plan.bytes)}) in <code>{plan.target}</code>, branch <code>{plan.branch}</code>, licence {plan.license}. Anyone will be able to download the pack once the catalog owner accepts it.</p>
      <ul className="modeling-pack__files">{plan.files.slice(0,12).map(f=><li key={f.path}><code>{f.path}</code> {size(f.bytes)}</li>)}{plan.files.length>12&&<li>… {plan.files.length-12} more</li>}</ul>
      <div className="modeling-pack__row">
        <StudioButton data-dialog-autofocus onClick={()=>setPlan(null)}>Cancel</StudioButton>
        <StudioButton variant="primary" onClick={publish}>Publish</StudioButton>
      </div>
    </div></StudioDialog>}
  </StudioSection>;
}
