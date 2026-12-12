// Texture baking section of the modeling workbench (4.1.0): bakes normal / occlusion / curvature maps and procedural
// wear from a detailed source node into a node's UVs (and its LOD levels) through modeling_texture_bake, the same MCP
// operation agents use. "Bake" previews the maps without saving; "Bake and save" stores the node's "bake" key as the
// next revision, so build, GLB export and live packets carry the textures.
import {useEffect,useState} from 'react';
import {StudioBadge,StudioButton,StudioCheckbox,StudioField,StudioSection,StudioSelect} from '../ui';

type Json=Record<string,unknown>;
type Op=(name:string,params:Json)=>Promise<Json>;
const isObject=(v:unknown):v is Json=>!!v&&typeof v==='object'&&!Array.isArray(v);
const MAPS=['normal','occlusion','curvature'] as const;

export default function ModelingBakePanel({name,revision,nodes,busy,run,call}:{name:string;revision:number;nodes:Json[];busy:boolean;
  run:(work:()=>Promise<Json|void>)=>Promise<void>;call:Op}){
  const visible=nodes.filter(n=>isObject(n.geometry)&&!n.construction).map(n=>String(n.id));
  const withGeometry=nodes.filter(n=>isObject(n.geometry)).map(n=>String(n.id));
  const [target,setTarget]=useState('');
  const [source,setSource]=useState('');
  const [resolution,setResolution]=useState(512);
  const [maps,setMaps]=useState<Record<string,boolean>>({normal:true,occlusion:true,curvature:false});
  const [wear,setWear]=useState('');
  const [lods,setLods]=useState(false);
  const [presets,setPresets]=useState<string[]>([]);
  const [result,setResult]=useState<Json[]>([]);
  useEffect(()=>{
    void call('modeling_catalog',{}).then(r=>{
      const bake=isObject(r.textureBake)?r.textureBake:{};
      setPresets(Array.isArray(bake.wearPresets)?bake.wearPresets.map(String):[]);
    }).catch(()=>{});
  },[call]);
  // Start from the node's saved bake settings when the target changes.
  const node=target||visible[0]||'';
  useEffect(()=>{
    const saved=nodes.find(n=>n.id===node);
    const bake=saved&&isObject(saved.bake)?saved.bake:null;
    setSource(bake&&typeof bake.source==='string'?bake.source:'');
    if(bake&&typeof bake.resolution==='number')setResolution(bake.resolution);
    if(bake&&Array.isArray(bake.maps))setMaps(Object.fromEntries(MAPS.map(m=>[m,(bake.maps as unknown[]).includes(m)])));
    setWear(bake&&typeof bake.wear==='string'?bake.wear:bake&&isObject(bake.wear)&&typeof bake.wear.preset==='string'?bake.wear.preset:'');
    setLods(!!(bake&&bake.lods));
    setResult([]);
  },[node,name]);// eslint-disable-line react-hooks/exhaustive-deps
  if(!visible.length)return null;
  const settings=()=>{
    const bake:Json={resolution,maps:MAPS.filter(m=>maps[m]),lods};
    if(source)bake.source=source;
    if(wear)bake.wear=wear;
    return bake;
  };
  const bake=(save:boolean)=>run(async()=>{
    const params:Json={name,node,bake:settings(),thumbnail:128};
    if(save){params.save=true;params.expectedRevision=revision;}
    const r=await call('modeling_texture_bake',params);
    setResult(Array.isArray(r.textureBakes)?r.textureBakes.filter(isObject):[]);
    return save?r:undefined;
  });
  const targets=result.flatMap(b=>Array.isArray(b.targets)?b.targets.filter(isObject):[]);
  return <StudioSection title="Texture baking" actions={<>
    <StudioButton size="sm" disabled={busy||!MAPS.some(m=>maps[m])} onClick={()=>void bake(false)}>Bake</StudioButton>
    <StudioButton size="sm" variant="primary" disabled={busy||!MAPS.some(m=>maps[m])} onClick={()=>void bake(true)}>Bake and save</StudioButton>
  </>}>
    <div className="au-row">
      <StudioField label="Node" htmlFor="modeling-bake-node">
        <StudioSelect id="modeling-bake-node" value={node} onChange={e=>setTarget(e.target.value)}>
          {visible.map(n=><option key={n} value={n}>{n}</option>)}
        </StudioSelect>
      </StudioField>
      <StudioField label="Detailed source" htmlFor="modeling-bake-source">
        <StudioSelect id="modeling-bake-source" value={source} onChange={e=>setSource(e.target.value)}>
          <option value="">itself</option>
          {withGeometry.filter(n=>n!==node).map(n=><option key={n} value={n}>{n}</option>)}
        </StudioSelect>
      </StudioField>
      <StudioField label="Resolution" htmlFor="modeling-bake-resolution">
        <StudioSelect id="modeling-bake-resolution" value={resolution} onChange={e=>setResolution(Number(e.target.value))}>
          {[256,512,1024,2048].map(r=><option key={r} value={r}>{r}</option>)}
        </StudioSelect>
      </StudioField>
      <StudioField label="Wear" htmlFor="modeling-bake-wear">
        <StudioSelect id="modeling-bake-wear" value={wear} onChange={e=>setWear(e.target.value)}>
          <option value="">none</option>
          {presets.map(p=><option key={p} value={p}>{p}</option>)}
        </StudioSelect>
      </StudioField>
    </div>
    <div className="au-row">
      {MAPS.map(m=><StudioCheckbox key={m} label={m} checked={!!maps[m]} onChange={e=>setMaps(v=>({...v,[m]:e.target.checked}))}/>)}
      <StudioCheckbox label="LOD levels" checked={lods} onChange={e=>setLods(e.target.checked)}/>
    </div>
    {targets.map(t=><div key={String(t.target)} className="modeling-workbench__bake">
      <p className="modeling-workbench__hint">{String(t.target)}: <StudioBadge>{Math.round(Number(t.coverage)*100)}% UV</StudioBadge>{' '}
        <StudioBadge tone={Number(t.hitRatio)>.95?'success':'warning'}>{Math.round(Number(t.hitRatio)*100)}% hits</StudioBadge>{' '}
        {String(t.milliseconds)} ms</p>
      <div className="modeling-workbench__parts">
        {(Array.isArray(t.images)?t.images.filter(isObject):[]).map(im=><figure key={String(im.name)} className="modeling-workbench__map">
          {typeof im.thumbnail==='string'&&<img src={im.thumbnail} alt={String(im.map)+' map of '+String(t.target)} width={128} height={128}/>}
          <figcaption>{String(im.map)}</figcaption>
        </figure>)}
      </div>
    </div>)}
  </StudioSection>;
}
