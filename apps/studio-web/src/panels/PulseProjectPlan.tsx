import {memo} from 'react';
import {StudioButton} from '../ui';
import type {PulseSummary, PulseProjectMap} from '../types';
import {ms,heat} from './pulse';
import {mapPeaks} from './pulseMap';

const percent=(value:number,total:number)=>100*value/total+'%';

// One path per Studio terrain color. SVG clips the last partial stride to
// the authored extents, so object markers stay aligned with the XZ grid.
const ProjectTerrain=memo(function ProjectTerrain({map}:{map:PulseProjectMap}) {
  const {width:w,height:h,stride,terrain,objects,roads}=map;
  const paths=new Map<number,string[]>(), columns=Math.ceil(w/stride);
  terrain.forEach((rgb,i)=>{
    const parts=paths.get(rgb)??[];
    parts.push('M'+(i%columns)*stride+' '+Math.floor(i/columns)*stride+'h'+stride+'v'+stride+'h-'+stride+'Z');
    paths.set(rgb,parts);
  });
  const point=Math.max(0.1,Math.min(w,h)/190);
  return <svg viewBox={'0 0 '+w+' '+h} aria-hidden="true" preserveAspectRatio="none">
    <g shapeRendering="crispEdges">
      {[...paths].map(([color,d])=><path key={color} fill={'rgb('+(color&255)+','+((color>>8)&255)+','+(color>>16)+')'} d={d.join('')}/>)}
    </g>
    {roads.map(([a,b],i)=><line key={i} x1={objects[a][0]} y1={objects[a][1]} x2={objects[b][0]} y2={objects[b][1]}
      stroke="var(--au-text-muted)" strokeWidth={point}/>)}
    {objects.map(([x,z],i)=><circle key={i} cx={x} cy={z} r={point}
      fill="var(--au-text)" stroke="var(--au-canvas)" strokeWidth={point/3}/>)}
  </svg>;
});

export default function PulseProjectPlan({data,map,layer,selected,t,inspect,pending}:{
  data:PulseSummary;map:PulseProjectMap;layer:number|null;selected:number;pending:boolean;
  t:(key:string)=>string;inspect:(frame:number,index:number)=>void;
}) {
  const {points,omitted}=mapPeaks(data,map,layer);
  const {width:w,height:h}=map;
  return <>
    <div className="pulse-key">
      <b>{map.mapRegion} · {w} × {h}</b>
      <span>X → · Z ↓</span>
      <span>{t('Cell size')} {data.cellSize}</span>
    </div>
    <div className="pulse-scroll pulse-plan-scroll">
      <div className="pulse-plan" role="group" aria-label={t('Project map')} style={{aspectRatio:w+' / '+h,maxWidth:(28*w/h)+'rem'}}>
        <ProjectTerrain map={map}/>
        {points.map(({index,x,z,width,height,eyeX,eyeZ})=>{
          const g=data.hotspots[index];
          const title=t('Inspect')+' #'+g.worstFrame+' · '+ms(g.peakMs)+' · X '+eyeX.toFixed(2)+' · Z '+eyeZ.toFixed(2);
          const range=heat(g.peakMs,data.budgetMs);
          return <StudioButton key={index} variant="ghost" title={title} aria-label={title} disabled={pending}
            className={'pulse-point pulse-'+range} aria-current={index===selected}
            onClick={()=>inspect(g.worstFrame,index)}
            style={{left:percent(x,w),top:percent(z,h),width:percent(width,w),height:percent(height,h)}}>
            <span className="pulse-heat" style={{opacity:Math.min(.78,.15+.42*g.peakMs/data.budgetMs)}}/>
            <span className="pulse-peak" style={{left:percent(eyeX-x,width),top:percent(eyeZ-z,height)}}/>
          </StudioButton>;
        })}
      </div>
    </div>
    <small>{t('Select a colored cell to inspect its slowest frame. Rings mark camera positions.')}</small>
    {omitted>0 && <div><small>{t('Outside the map or missing coordinates')} · {omitted}</small></div>}
    {(map.partial || map.stride>1) && <div><small>{t('Sampled scene plan')} · {t('Stride')} {map.stride}</small></div>}
  </>;
}
