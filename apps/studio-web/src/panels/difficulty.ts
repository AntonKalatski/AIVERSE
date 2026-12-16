export type Pair = [number, number];
export const options=['hpPercent','thinkTicks','waveCountPercent','waveIntervalPercent','rewardPercent'] as const;
export type Parameter=typeof options[number];
export type Tuning=Partial<Record<Parameter,number[]>>;
export type Settings=Partial<Record<Parameter,number>>;
export type Sample = {comparison?:{losses:number;matches:number;heroLevel:number};id:string; matches:number; losses:number; starts?:{matches:number; losses:number}[]};
export type Policy = {mode:string; ease?:number; harden?:number; step?:number; minGames?:number;
  powerShare?:number; weights?:number[]; excluded?:number[]};
export type Cohort = {from:number;profile:string;heroLevel?:number;presets:Sample[]};
export type Forecast = {players:number;retryPercent:number;maxAttempts:number;attemptSeconds:number;initial:number;cost:number;reward:number};
export type Spec = {forecast?:Partial<Forecast>;tuning?:Tuning;policy?:Policy;profile?:string;heroLevel?:number;cohorts?:Cohort[];curve?:Pair[]; rules?:Pair[]; presets:Sample[]; maxStep?:number};
export type Fit = {settings?:Record<string,Settings>;warnings:string[]; levels:{
  matches?:number;losses?:number;heat?:'target'|'near'|'hard'|'easy'|'sensitive'|'unknown';comparisonLevel?:number;comparisonDelta?:number;
  profile?:string;heroLevel?:number;level:number; target:Pair; lossRate:number; preset:string|null; deviation:number; inRange:boolean
}[]};

export function initial():Spec {
  return {curve:[[1,.15],[5,.4],[10,.7]], presets:[]};
}

export const count = (s:Spec) => s.rules?.length ?? s.curve!.at(-1)![0];
export const percent = (x:number) => Math.round(x*1000)/10;

// GPU-TWIN: exempt — pointer editing of a small Studio document.
export function paint(s:Spec, from:Pair, to:Pair):Spec {
  const size=count(s);
  const position = (x:number) => Math.min(size,Math.max(1,Math.round(x)));
  const start=position(from[0]), end=position(to[0]);
  const points=new Map(s.curve);
  const rules=s.rules?.slice();
  const edge = rules && Math.abs(rules[start-1][0]-from[1]) > Math.abs(rules[start-1][1]-from[1]) ? 1 : 0;
  for (let i=Math.min(start,end);i<=Math.max(start,end);i++) {
    const t=start===end ? 1 : (i-start)/(end-start);
    const y=Math.max(0,Math.min(1,Math.round((from[1]+(to[1]-from[1])*t)*1000)/1000));
    if (rules) {
      const [lo,hi]=rules[i-1];
      rules[i-1]=edge ? [lo,Math.max(lo,y)] : [Math.min(hi,y),hi];
    } else points.set(i,y);
  }
  return rules ? {...s,rules} : {...s,curve:[...points].sort(([a],[b])=>a-b)};
}

export function changeMode(s:Spec, levels:Fit['levels']):Spec {
  const {curve,rules,...rest}=s;
  return s.rules
    ? {...rest,curve:levels.map(({level,target:[a,b]})=>[level,(a+b)/2])}
    : {...rest,rules:levels.map(({target:[p]})=>[Math.max(0,p-.05), Math.min(1,p+.05)])};
}

export function importSpec(data:unknown, base:Spec):Spec {
  if (!data || typeof data!=='object') throw new Error('Invalid JSON');
  if ('samples' in data && Array.isArray(data.samples)) {
    const presets=data.samples.map(({id,matches,losses,starts,...extra})=>({id,matches,losses,starts,...(extra.comparison?{comparison:extra.comparison}:{})}));
    const {cohorts,profile,heroLevel,tuning,...rest}=base;
    const report=data as Partial<Spec>;
    return {...rest, presets,tuning:report.tuning,profile:report.profile,heroLevel:report.heroLevel, maxStep:Math.min(base.maxStep??presets.length-1,presets.length-1)};
  }
  return data as Spec; // Workspace validates the entire document before accepting it.
}

export function templateCurve(s:Spec, values:number[], levels:number, stairs=false):Spec {
  const {rules,...rest}=s;
  const curve:Pair[]=[];
  for(let i=0;i<levels;i++) {
    const x=i*10/Math.max(1,levels-1), k=Math.floor(x);
    const rate=stairs?values[k]:values[k]+(values[Math.min(k+1,10)]-values[k])*(x-k);
    const point:Pair=[i+1,Math.round(rate*1000)/100000];
    // Keep only the endpoints of straight segments, including plateaus.
    const a=curve.at(-2), b=curve.at(-1);
    if(a&&b&&Math.abs((b[1]-a[1])*(point[0]-b[0])-(point[1]-b[1])*(b[0]-a[0]))<1e-10) curve.pop();
    curve.push(point);
  }
  return {...rest,curve};
}

export function pairedSamples(ids:string[], rounds:string[][][]) {
  const samples=ids.map(id=>({id,matches:0,losses:0,starts:[{matches:0,losses:0},{matches:0,losses:0}]}));
  let dropped=0;
  for(const round of rounds) {
    // All candidates must see the same seeds and both starts.
    if(round.length!==ids.length||round.some(pair=>pair.length!==2||pair.some(r=>r!=='win'&&r!=='loss'))) {
      dropped++;continue;
    }
    round.forEach((pair,i)=>pair.forEach((result,side)=>{
      const s=samples[i], loss=Number(result==='loss');
      s.matches++;s.losses+=loss;
      s.starts[side].matches++;s.starts[side].losses+=loss;
    }));
  }
  return {samples,dropped};
}

export function clearMeasurements(s:Spec):Spec {
  const {profile,heroLevel,cohorts,maxStep,tuning,...rest}=s;
  return {...rest,presets:[]};
}

export function withStage(s:Spec,stage:Cohort,tuning?:Tuning):Spec {
  const {from,profile,heroLevel,presets}=stage;
  const same=sameGrid(s.tuning,tuning)&&presets.length===s.presets.length&&presets.every((p,i)=>p.id===s.presets[i].id);
  if(from===1) return {...s,profile,heroLevel,presets,tuning,maxStep:same?s.maxStep:Math.min(1,presets.length-1),cohorts:same?s.cohorts:undefined};
  if(!same) throw new Error('Measure level 1 first');
  const cohorts=[...(s.cohorts??[]).filter(c=>c.from!==from),stage].sort((a,b)=>a.from-b.from);
  return {...s,cohorts};
}

export function sameGrid(a?:Tuning,b?:Tuning) {
  return options.every(key=>String(a?.[key])===String(b?.[key]));
}
export function parseGrid(text:Partial<Record<Parameter,string>>) {
  const tuning:Tuning={};
  let size=1;
  for(const key of options) {
    if(!text[key]?.trim())continue;
    const values=text[key]!.split(',').map(v=>Number(v.trim()));
    const ticks=key==='thinkTicks';
    if(values.some(v=>!Number.isInteger(v)||v<(ticks?1:10)||v>(ticks?3600:300))||
        new Set(values).size!==values.length) return undefined;
    size*=values.length;
    if(size>32)return undefined;
    tuning[key]=values;
  }
  return size<2?undefined:{tuning,size};
}

// Compare only complete paired seeds shared across every configuration and both builds.
export function compareSamples(ids:string[],rounds:string[][][],comparisonLevel:number) {
  if(!comparisonLevel)return pairedSamples(ids,rounds);
  const {samples,dropped}=pairedSamples([...ids,...ids],rounds);
  const primary=samples.slice(0,ids.length).map((sample,k)=>{
    const {losses,matches}=samples[ids.length+k];
    return {...sample,comparison:{losses,matches,heroLevel:comparisonLevel}};
  });
  return {samples:primary,dropped};
}
