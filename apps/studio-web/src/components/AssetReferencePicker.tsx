import {referenceTarget} from '../ui/useReferenceDrag';
import { useEffect, useMemo, useState, useRef, useLayoutEffect } from 'react';
import type { DragEvent } from 'react';
import { StudioDialog } from '../ui';
import { Box, ChevronDown, File, FolderSearch, Palette, Search, X } from 'lucide-react';
import { invoke, onNativeEvent } from '../bridge';
import { assetFileName, assetKind, assetFolders, assetParent } from '../assetTree';
import type { StudioAsset, StudioAssetList, StudioMaterialLibrary } from '../types';
import {compatibleMesh, contentPath, materialId, projectFile, rendererReference, projectMesh, referenceLocation, type ReferenceLocation} from '../referenceLogic';
import {ReferencePreview} from './ReferencePreview';
import {useReferenceSource} from './ReferenceProvider';
import {locateReference} from '../assetNavigation';
import './AssetReferencePicker.css';

export const STUDIO_ASSET_DRAG_MIME = 'application/x-aiverse-content-path';

export interface AssetReferencePickerProps {
  value: string;
  onChange: (value: string) => void;
  disabled?: boolean;
  label: string;
  /** Only matching kinds are selectable; omit for all files. */
  kinds?: ReadonlyArray<ReturnType<typeof assetKind>>;
  allowClear?: boolean;
  /** Folder references use content-relative paths, not file GUIDs. */
  folderMode?: boolean;
  reference?: 'mesh'|'material';
  slot?:string;
  inherited?:boolean;
  fallbackMaterial?:string;
  mixed?:boolean;
}

/** Engine built-in meshes offered by model pickers (no file in content/). */
export const BUILTIN_MESHES: ReadonlyArray<{ value: string; label: string }> = [
  { value: 'builtin:cube', label: 'Cube' }, { value: 'builtin:sphere', label: 'Sphere' }];
const builtinLabel = (value: string) => {
  const item = BUILTIN_MESHES.find(entry => entry.value === value);
  return item ? item.label + ' (built-in)' : value;
};
const emptyCatalog: StudioAssetList = { root: 'content', files: [], folders: [] };
const normalized=contentPath;
const MATERIAL='application/x-aiverse-material';
const ENTITY='application/x-aiverse-entity';

/** Asset reference editor shared by any inspector/panel, never a filesystem picker. */
export default function AssetReferencePicker({
  value, onChange, disabled=false, label, kinds, allowClear=true, folderMode=false, reference, slot, inherited, mixed, fallbackMaterial
}: AssetReferencePickerProps) {
  const material=reference==='material';
  const [library,setLibrary]=useState<StudioMaterialLibrary>({library:{}});
  const [hover,setHover]=useState(false);
  const [draft,setDraft]=useState<string|null>(null);
  const request=useRef(0);
  const [open, setOpen] = useState(false);
  const [search, setSearch] = useState('');
  const [catalog, setCatalog] = useState<StudioAssetList>(emptyCatalog);
  const [error, setError] = useState('');
  const [loading, setLoading] = useState(false);
  const [version, setVersion] = useState(0);

  useLayoutEffect(()=>{
    setDraft(null);setError('');setHover(false);
    return ()=>{++request.current};
  },[value,disabled,mixed,version,slot]);
  useEffect(() => onNativeEvent((event) => {
    if (event === 'workspace.changed' || event === 'document.changed' || event === 'assets.changed') setVersion(n => n + 1);
  }), []);

  const source=useReferenceSource();
  const effective=mixed?'':value||fallbackMaterial||'';
  const fallbackLabel=fallbackMaterial?fallbackMaterial+' (all slots)':undefined;
  const external=reference==='mesh'?projectMesh(effective):undefined;
  const [externalFile,setExternalFile]=useState('');
  useEffect(()=>{
    let live=true;
    setExternalFile('');
    if(external)void source.hasProjectFile(external).then(found=>{
      if(live&&found)setExternalFile(external);
    }).catch(()=>{});
    return ()=>{live=false};
  },[source,external]);
  useLayoutEffect(()=>{setCatalog(emptyCatalog);setLibrary({library:{}})},[source]);
  const folderPaths = (list: StudioAssetList) => new Set([
    ...(list.folders??[]).map(item=>normalized(item.path)),
    ...assetFolders(list.files).map(item=>item.path)
  ].filter((path):path is string=>Boolean(path)));
  const folders = useMemo(()=>folderMode&&open?[...folderPaths(catalog)].filter(path=>path.toLowerCase().includes(search.toLowerCase())).sort((a,b)=>a.localeCompare(b)).slice(0,500):[],[open,folderMode,catalog,search]);

  useEffect(() => {
    if(!open&&(!effective||external||effective.startsWith('builtin:')||effective.endsWith(' (built-in)')))return;
    let alive = true;
    setLoading(open);
    const load=material?source.materials().then(result=>{
      if(alive)setLibrary(result);
      return emptyCatalog;
    }):source.assets();
    void load.then(result => {
      if (alive) { setCatalog(result); setError(''); }
    }).catch(cause => {
      if (alive&&open) setError(String(cause instanceof Error ? cause.message : cause));
    }).finally(() => { if (alive) setLoading(false); });
    return () => { alive = false; };
  }, [open, source, effective, external, material]);

  const location=useMemo<ReferenceLocation|undefined>(()=>{
    if(!effective)return;
    if(folderMode){
      const path=normalized(effective);
      if(path&&folderPaths(catalog).has(path))return {target:'folder',path};
      return;
    }
    if(external)return external===externalFile?{target:'project',path:external}:undefined;
    return referenceLocation(effective,catalog.files,material?library:undefined);
  },[effective,folderMode,external,externalFile,catalog,material,library]);
  const shown=!material&&location?.target==='asset'&&!value.startsWith('content/')?location.path:value;
  const previewPath=location?.target==='project'?location.path:
    location?.target==='asset'?'content/'+location.path:undefined;
  const destination=location?.target==='material'?'Materials':'Assets';
  const locateLabel='Find '+label+' in '+destination;
  const locateHint=location?locateLabel+' · '+(previewPath??location.path):
    mixed?'Multiple values':effective?'No project file for this reference':'No resource assigned';

  const permitted = (asset: StudioAsset) => (reference!=='mesh'||compatibleMesh(asset)) && (!kinds?.length || kinds.includes(assetKind(asset.path))) &&
    (!kinds?.includes('image') || kinds.length !== 1 || !asset.importer || asset.importer === 'texture');
  const files = useMemo(() => !open||material||folderMode?[]:catalog.files.filter(asset => permitted(asset) &&
    (asset.path.toLocaleLowerCase().includes(search.toLocaleLowerCase()) ||
     asset.guid?.toLocaleLowerCase().includes(search.toLocaleLowerCase())))
    .sort((a,b) => a.path.localeCompare(b.path)).slice(0, 500),
  [open, folderMode, material, catalog, kinds, search, reference]);

  const choose = (asset: StudioAsset) => {
    if (disabled || folderMode || !permitted(asset)) return;
    if (!asset.guid) { setError('Asset is missing a GUID. Refresh the project Assets catalog.'); return; }
    if(mixed||value!=='content/'+asset.path&&value!==asset.path&&value!==asset.guid)onChange(asset.guid);
    setError('');
    setOpen(false);
  };
  const assign=async(raw:string,source='text')=>{
    if(disabled)return;
    const token=++request.current;
    setError('');setDraft(null);
    try{
      let text=raw.trim();
      if(source===ENTITY&&slot){
        const inspector=await invoke('studio.inspect',{entityId:text});
        text=rendererReference(inspector.components,slot)??'';
      }
      if(!text)throw new Error('No compatible reference.');
      if(!mixed&&text===value&&source!==STUDIO_ASSET_DRAG_MIME)return;
      let next:string|undefined;
      if(material){
        const data=await invoke('studio.materials',{});
        next=materialId(data,text,source===STUDIO_ASSET_DRAG_MIME);
      }else if(reference==='mesh'&&source!==STUDIO_ASSET_DRAG_MIME&&BUILTIN_MESHES.some(item=>item.value===text)){
        next=text;
      }else{
        const data=await invoke('studio.assets',{});
        const path=normalized(text);
        const file=source===STUDIO_ASSET_DRAG_MIME?data.files.find(f=>f.path===path):projectFile(data.files,text);
        if(folderMode){
          const valid=folderPaths(data);
          const folder=path&&valid.has(path)?path:file&&assetKind(file.path)==='image'?assetParent(file.path):'';
          if(folder&&valid.has(folder))next=folder;
        }else if(file&&permitted(file))next=!mixed&&value==='content/'+file.path?value:file.guid;
      }
      if(token!==request.current)return;
      if(!next)throw new Error(material?'Choose a material from this project.':reference==='mesh'?
        'Choose a project mesh (.glb, .gltf or .obj).':'No compatible project asset. Check its path and type.');
      if(mixed||next!==value)onChange(next);
      setOpen(false);
    }catch(cause){if(token===request.current)setError(cause instanceof Error?cause.message:String(cause))}
  };
  const accepts=(type:string)=>!disabled&&(type===STUDIO_ASSET_DRAG_MIME||material&&type===MATERIAL||!!reference&&type===ENTITY);
  const dragType=(event:DragEvent<HTMLElement>)=>
    [STUDIO_ASSET_DRAG_MIME,MATERIAL,ENTITY].find(type=>accepts(type)&&event.dataTransfer.types.includes(type));
  const drop=(event:DragEvent<HTMLElement>)=>{
    const type=dragType(event);
    setHover(false);
    if(!type)return;
    event.preventDefault();event.stopPropagation();
    void assign(event.dataTransfer.getData(type),type);
  };
  const dragOver=(event:DragEvent<HTMLElement>)=>{
    if(!dragType(event))return;
    event.preventDefault();event.stopPropagation();
    event.dataTransfer.dropEffect='copy';setHover(true);
  };
  const namesFound=open&&material?Object.keys(library.library).filter(name=>
    (name+' '+(library.files?.[name]??'')).toLowerCase().includes(search.trim().toLowerCase())).sort():[];
  const Icon=material?Palette:kinds?.includes('model')?Box:folderMode?FolderSearch:File;
  const display=material?shown:shown.startsWith('builtin:')?builtinLabel(shown):assetFileName(shown);
  const hint=[mixed?'Mixed values':shown||fallbackLabel,!mixed&&shown!==value?value:'',inherited?'Inherited · changes apply only to this object':'',
    'Drop or paste a reference · click the preview to browse'].filter(Boolean).join(' · ');
  function browse(){++request.current;setError('');setSearch('');setOpen(true)}
  const reset=reference==='mesh'?'builtin:cube':'';
  const resetLabel=reference==='mesh'?'Reset mesh to Cube':material?'Use default material':'Clear '+label;
  return <div className="studio-asset-reference" data-reference-target="" ref={referenceTarget({accepts,assign})}
    data-drop={hover||undefined} onDragOver={dragOver} onDrop={drop}
    onDragLeave={event=>{if(!(event.relatedTarget instanceof Node)||!event.currentTarget.contains(event.relatedTarget))setHover(false)}}>
    <div className="studio-asset-reference__control" title={hint}>
      <button type="button" className="reference-preview" onClick={browse} disabled={disabled}
        title={'Choose '+label+' · '+(mixed?'Mixed values':shown||fallbackLabel||'None')} aria-label={'Browse '+label}>
        <ReferencePreview value={effective} path={previewPath}
          material={material&&location?library.library[effective]:undefined} fallback={<Icon size={15}/>}/>
      </button>
      <input className="au-input" disabled={disabled} aria-label={label} autoComplete="off" spellCheck={false}
        value={draft??(mixed?'':display)} placeholder={mixed?'—':fallbackLabel??(material?'Default':'None')}
        onFocus={event=>event.currentTarget.select()} onBlur={()=>setDraft(null)}
        onCopy={event=>{if(value&&!mixed&&draft===null){event.preventDefault();event.clipboardData.setData('text/plain',value)}}}
        onPaste={event=>{event.preventDefault();void assign(event.clipboardData.getData('text/plain'))}}
        onChange={event=>setDraft(event.currentTarget.value)}
        onKeyDown={event=>{
          if(event.key==='Escape'){++request.current;setDraft(null);setError('');event.currentTarget.blur()}
          if(event.key==='Enter'||event.key==='ArrowDown'){
            event.preventDefault();
            if(event.key==='Enter'&&draft?.trim())void assign(draft);
            else browse();
          }
        }}/>
      <button type="button" disabled={disabled} title={'Choose '+label} aria-label={'Choose '+label}
        onClick={browse}><ChevronDown size={14}/></button>
      {allowClear&&(mixed||value&&value!==reset)&&<button type="button" disabled={disabled} title={resetLabel}
        onClick={()=>{++request.current;setError('');onChange(reset)}} aria-label={resetLabel}><X size={13}/></button>}
      <button type="button" className="reference-locate" disabled={!location||!source.project}
        title={locateHint} aria-label={locateLabel}
        onClick={()=>{if(location)locateReference(source.project,location)}}><FolderSearch size={15}/></button>
    </div>
    {error && !open && <p role="alert">{error}</p>}
    {open && <StudioDialog className="studio-asset-reference__overlay" label={'Choose '+label}
      onDismiss={() => setOpen(false)}>
      <section className="studio-asset-reference__dialog">
        <header><strong>Choose {label}</strong>
          <button type="button" aria-label="Close asset chooser" onClick={() => setOpen(false)}><X size={18}/></button>
        </header>
        <label className="studio-asset-reference__search"><Search size={16}/>
          <input data-dialog-autofocus value={search} onChange={event => setSearch(event.target.value)}
            placeholder={material?'Search materials…':folderMode?'Search folder path…':'Search name, path or GUID…'} aria-label="Search assets"/>
        </label>
        <div className="studio-asset-reference__results" role="listbox" aria-label="Available assets">
          {loading && <p>Loading assets…</p>}
          {error && <p role="alert">{error}</p>}
          {material&&!loading&&namesFound.map(name=><button type="button" key={name} role="option" aria-selected={!mixed&&value===name}
            onClick={()=>{if(!disabled){if(mixed||value!==name)onChange(name);setOpen(false)}}}>
            <span className="reference-option"><ReferencePreview value={name} material={library.library[name]} fallback={null}/>{name}</span>
            <small>{library.files?.[name]}</small></button>)}
          {!loading && !error && (material?!namesFound.length:folderMode?!folders.length:!files.length && !kinds?.includes('model')) && <p>No matching assets.</p>}
          {folderMode && !loading && folders.map(path=><button type="button" key={path} role="option" aria-selected={value===path} onClick={()=>{if(!disabled){onChange(path);setOpen(false);}}}><span>{assetFileName(path)}</span><small>{path}</small></button>)}
          {!folderMode && kinds?.includes('model') && BUILTIN_MESHES
            .filter(item => item.label.toLocaleLowerCase().includes(search.toLocaleLowerCase()))
            .map(item => <button type="button" key={item.value} role="option" aria-selected={!mixed&&value === item.value}
              onClick={() => { if (!disabled) { if(mixed||value!==item.value)onChange(item.value); setOpen(false); } }}>
              <span className="reference-option"><ReferencePreview value={item.value} fallback={null}/>{item.label}</span><small>Built-in mesh</small>
            </button>)}
          {!folderMode && !loading && files.map(asset => <button type="button" key={asset.path}
            role="option" aria-selected={!mixed&&(value === asset.guid || value === asset.path || value === 'content/' + asset.path)}
            onClick={() => choose(asset)}>
            <span className="reference-option"><ReferencePreview value={asset.path} path={'content/'+asset.path} fallback={<File size={14}/>}/>{assetFileName(asset.path)}</span>
            <small>{asset.path}{asset.guid ? ' · '+asset.guid : ''}</small>
          </button>)}
        </div>
        <footer>{material?'Materials from this project.':folderMode?'Choose a content folder or drop a texture to select its parent folder.':kinds?.includes('model') ? 'Built-in meshes or models under project/content.' :
          'Only assets under project/content are selectable.'} Drag from Assets to assign.</footer>
      </section>
    </StudioDialog>}
  </div>;
}
