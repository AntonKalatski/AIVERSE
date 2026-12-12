// Modeling workbench sections for model from a picture and 3D text / logos (docs/modeling.md). A picture is compared
// with the model from the chosen view through modeling_view (overlay, IoU, hints in metres); its silhouette becomes an
// "outline" or "lathe" node through modeling_reference. Text and SVG logos are checked with modeling_outline and added
// as nodes with modeling_edit, so revisions and undo stay in the native host. File inputs are ordinary widgets; no
// pointer actions are resolved here.
import {useEffect,useState} from 'react';
import {invoke} from '../bridge';
import {StudioAlert,StudioButton,StudioField,StudioInput,StudioSection,StudioSelect} from '../ui';

type Json=Record<string,unknown>;
const isObject=(v:unknown):v is Json=>!!v&&typeof v==='object'&&!Array.isArray(v);
async function op(name:string,params:Json):Promise<Json>{
  const reply=await invoke('studio.op',{op:name,params});
  const result=reply.result;
  if(!isObject(result))throw new Error(name+': invalid reply');
  if(typeof result.error==='string')throw new Error(result.error);
  return result;
}
const VIEWS=['front','back','left','right','top','bottom'];
function readFile(file:File,asText:boolean):Promise<string>{
  return new Promise((resolve,reject)=>{
    const reader=new FileReader();
    reader.onerror=()=>reject(reader.error);
    reader.onload=()=>resolve(String(reader.result));
    if(asText)reader.readAsText(file);else reader.readAsDataURL(file);
  });
}

export default function ModelingReferencePanel({name,revision,nodeIds,busy,edit}:{name:string;revision:number;nodeIds:string[];busy:boolean;
  edit:(commands:Json[])=>Promise<void>}){
  const [picture,setPicture]=useState('');
  const [view,setView]=useState('front');
  const [fit,setFit]=useState('height');
  const [height,setHeight]=useState(1);
  const [match,setMatch]=useState<Json|null>(null);
  const [overlay,setOverlay]=useState('');
  const [text,setText]=useState('AIVERSE');
  const [font,setFont]=useState('inter-semibold');
  const [fonts,setFonts]=useState<string[]>(['inter-semibold','inter']);
  const [size,setSize]=useState(0.2);
  const [depth,setDepth]=useState(0.05);
  const [bevel,setBevel]=useState(0.004);
  const [profile,setProfile]=useState('chamfer');
  const [svg,setSvg]=useState('');
  const [info,setInfo]=useState<Json|null>(null);
  const [error,setError]=useState('');
  const [working,setWorking]=useState(false);
  useEffect(()=>{
    void op('modeling_outline',{}).then(r=>{if(Array.isArray(r.fonts))setFonts(r.fonts.filter(isObject).map(f=>String(f.name)));}).catch(()=>{});
  },[]);
  useEffect(()=>{setMatch(null);setOverlay('');},[name,revision,view,fit]);
  const task=async(work:()=>Promise<void>)=>{
    setWorking(true);setError('');
    try{await work();}catch(e){setError(String(e));}finally{setWorking(false);}
  };
  const freeId=(base:string)=>{let k=1;while(nodeIds.includes(base+k))++k;return base+k;};
  const compare=()=>task(async()=>{
    const r=await op('modeling_view',{name,view,fit,picture,width:384});
    setMatch(isObject(r.match)?r.match:null);
    setOverlay(typeof r.overlay_png_base64==='string'?'data:image/png;base64,'+r.overlay_png_base64:'');
  });
  const fromPicture=(kind:'outline'|'lathe')=>task(async()=>{
    const r=await op('modeling_reference',{picture,height});
    const geometry=r[kind];
    if(!isObject(geometry))throw new Error('No silhouette found in the picture');
    await edit([{op:'put',collection:'nodes',id:freeId(kind==='outline'?'picture':'turned'),value:{geometry}}]);
  });
  const textGeometry=():Json=>({kind:'text',text,font,size,depth,bevel,bevelProfile:profile});
  const logoGeometry=():Json=>({kind:'svg',svg,height:size*2,depth,bevel,bevelProfile:profile});
  const check=(geometry:Json)=>task(async()=>{setInfo(await op('modeling_outline',{geometry}));});
  const add=(id:string,geometry:Json)=>task(async()=>{await edit([{op:'put',collection:'nodes',id:freeId(id),value:{geometry}}]);});
  const disabled=busy||working;
  const hints=Array.isArray(match?.hints)?(match!.hints as unknown[]).map(String):[];
  const warnings=Array.isArray(info?.warnings)?(info!.warnings as unknown[]).map(String):[];
  return <>
    <StudioSection title="Model from a picture">
      {error&&<StudioAlert tone="danger">{error}</StudioAlert>}
      <div className="au-row">
        <StudioField label="Picture (PNG/JPEG, plain or transparent background)" htmlFor="modeling-picture">
          <StudioInput id="modeling-picture" type="file" accept="image/png,image/jpeg" disabled={disabled}
            onChange={e=>{const f=e.target.files?.[0];if(f)void readFile(f,false).then(setPicture).catch(x=>setError(String(x)));}}/>
        </StudioField>
      </div>
      <div className="au-row">
        <StudioField label="View" htmlFor="modeling-picture-view">
          <StudioSelect id="modeling-picture-view" value={view} onChange={e=>setView(e.target.value)}>
            {VIEWS.map(v=><option key={v} value={v}>{v}</option>)}
          </StudioSelect>
        </StudioField>
        <StudioField label="Fit" htmlFor="modeling-picture-fit">
          <StudioSelect id="modeling-picture-fit" value={fit} onChange={e=>setFit(e.target.value)}>
            <option value="height">by height</option><option value="width">by width</option><option value="stretch">stretch (shape only)</option>
          </StudioSelect>
        </StudioField>
        <StudioField label="Height, m" htmlFor="modeling-picture-height">
          <StudioInput id="modeling-picture-height" type="number" step={0.05} value={height} onChange={e=>setHeight(Number(e.target.value))}/>
        </StudioField>
      </div>
      <div className="au-row">
        <StudioButton size="sm" disabled={disabled||!picture||!name} onClick={()=>void compare()}>Compare with model</StudioButton>
        <StudioButton size="sm" disabled={disabled||!picture||!name} onClick={()=>void fromPicture('outline')}>Add extruded silhouette</StudioButton>
        <StudioButton size="sm" disabled={disabled||!picture||!name} onClick={()=>void fromPicture('lathe')}>Add turned (lathe) shape</StudioButton>
      </div>
      {overlay&&<img className="modeling-workbench__overlay" src={overlay} alt="Model over the picture: red is only in the picture, blue only in the model"/>}
      {match&&<p className="modeling-workbench__hint">Match {Math.round(Number(match.iou)*100)}% (IoU). Red: only in the picture, blue: only in the model.</p>}
      {hints.length>0&&<ul className="modeling-workbench__hints">{hints.map(h=><li key={h}>{h}</li>)}</ul>}
    </StudioSection>
    <StudioSection title="3D text and logos">
      <div className="au-row">
        <StudioField label="Text" htmlFor="modeling-text"><StudioInput id="modeling-text" value={text} onChange={e=>setText(e.target.value)}/></StudioField>
        <StudioField label="Font" htmlFor="modeling-font" hint="built-in, or a project path such as fonts/Brand.otf">
          <StudioInput id="modeling-font" list="modeling-fonts" value={font} onChange={e=>setFont(e.target.value)}/>
          <datalist id="modeling-fonts">{fonts.map(f=><option key={f} value={f}/>)}</datalist>
        </StudioField>
      </div>
      <div className="au-row">
        <StudioField label="Size (cap height), m" htmlFor="modeling-text-size"><StudioInput id="modeling-text-size" type="number" step={0.01} value={size} onChange={e=>setSize(Number(e.target.value))}/></StudioField>
        <StudioField label="Depth, m" htmlFor="modeling-text-depth"><StudioInput id="modeling-text-depth" type="number" step={0.01} value={depth} onChange={e=>setDepth(Number(e.target.value))}/></StudioField>
        <StudioField label="Bevel, m" htmlFor="modeling-text-bevel"><StudioInput id="modeling-text-bevel" type="number" step={0.001} value={bevel} onChange={e=>setBevel(Number(e.target.value))}/></StudioField>
        <StudioField label="Bevel profile" htmlFor="modeling-text-profile">
          <StudioSelect id="modeling-text-profile" value={profile} onChange={e=>setProfile(e.target.value)}>
            <option value="chamfer">chamfer</option><option value="round">round</option>
          </StudioSelect>
        </StudioField>
      </div>
      <div className="au-row">
        <StudioButton size="sm" disabled={disabled||!text} onClick={()=>void check(textGeometry())}>Check text</StudioButton>
        <StudioButton size="sm" disabled={disabled||!text||!name} onClick={()=>void add('text',textGeometry())}>Add text</StudioButton>
      </div>
      <div className="au-row">
        <StudioField label="SVG logo" htmlFor="modeling-svg">
          <StudioInput id="modeling-svg" type="file" accept="image/svg+xml,.svg" disabled={disabled}
            onChange={e=>{const f=e.target.files?.[0];if(f)void readFile(f,true).then(setSvg).catch(x=>setError(String(x)));}}/>
        </StudioField>
        <StudioButton size="sm" disabled={disabled||!svg} onClick={()=>void check(logoGeometry())}>Check logo</StudioButton>
        <StudioButton size="sm" disabled={disabled||!svg||!name} onClick={()=>void add('logo',logoGeometry())}>Add logo</StudioButton>
      </div>
      {info&&<p className="modeling-workbench__hint">{`Size ${(info.size as number[]|undefined)?.join(' × ')} m, ${info.regions} shapes, ${info.holes} holes, ${info.triangles} triangles, bevel ${info.bevel} m.`}</p>}
      {warnings.map(w=><StudioAlert key={w}>{w}</StudioAlert>)}
    </StudioSection>
  </>;
}
