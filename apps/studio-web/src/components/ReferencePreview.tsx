import type {CSSProperties,ReactNode} from 'react';
import {assetKind} from '../assetTree';
import {swatchTexture} from '../referenceLogic';
import {materialSwatchColor,type MaterialData} from '../panels/materialSchema';
import AssetThumb from './AssetThumb';

const unit=(value:unknown,fallback:number)=>typeof value==='number'&&Number.isFinite(value)
  ? Math.min(1,Math.max(0,value)):fallback;

// Lightweight swatch. Never move the scene camera or activate the material editor's preview.
function Swatch({data}:{data:MaterialData}){
  const texture=swatchTexture(data);
  const roughness=unit(data.roughness,.6);
  const metallic=unit(data.metallic,0);
  return <span className="reference-sphere" style={{
    backgroundColor:Array.isArray(data.color)?materialSwatchColor(data):texture?'#fff':'#9b9b9b',
    '--shine':.76-.56*roughness+.15*metallic,
    '--spread':(12+roughness*46)+'%',
    '--shade':.64+.26*metallic
  } as CSSProperties}>
    {texture&&texture.startsWith('content/')&&assetKind(texture)==='image'&&
      <AssetThumb path={texture} fallback={null}/>}
  </span>;
}

export function ReferencePreview({value,path,material,fallback}:{
  value:string;path?:string;material?:MaterialData;fallback:ReactNode;
}){
  const kind=path&&assetKind(path);
  return <span className="reference-art" aria-hidden="true">
    {material?<Swatch data={material}/>:
      path&&(kind==='model'||kind==='image')?<AssetThumb path={path} fallback={fallback}/>:
      value==='builtin:sphere'?<Swatch data={{color:[.69,.7,.72]}}/>:
      value==='builtin:cube'?<svg viewBox="0 0 32 32" width="86%" height="86%">
        <path fill="#d7d9de" d="M3 9 16 3 29 9 16 16Z"/>
        <path fill="#92959d" d="M3 9 16 16V30L3 23Z"/>
        <path fill="#595e67" d="M29 9 16 16V30L29 23Z"/>
      </svg>:fallback}
  </span>;
}
