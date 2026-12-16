import {useEffect,useState,type ReactNode} from 'react';
import {StudioButton,StudioCheckbox,StudioInput,StudioSelect,StudioTextarea} from '../ui';
import {percent,type Forecast,type Spec} from './difficulty';

export type CurveDocument = {version:string; spec:Spec|null; presets?:string[]; canRollback?:boolean;
  experiment?:{id:string;percentB:number;variant:{spec:Spec;presets:string[]}}};
type Totals={completed:number;exited:number;blocked:number;deficit:number;retries:number;seconds:number;secondsPerPlayer:number};
type Sample={players:number;rate:number;interval:number[];signal:'ease'|'harden'|'hold'|'insufficient'};
type Stage=Omit<Totals,'secondsPerPlayer'>&{level:number;target:number[];observed:Record<string,Sample>;rate:number};
type Result={capturedAt?:number;levels:Stage[];totals:Totals};
type Props={
  project:string;doc:CurveDocument;draft:Spec;dirty:boolean;
  operation:<T>(project:string,name:string,params:Record<string,unknown>)=>Promise<T>;
  request:(task:()=>Promise<void>)=>Promise<void>;
  number:(label:string,value:number,set:(n:number)=>void,max:number,min:number)=>ReactNode;
  edit:(s:Spec)=>void;saved:(doc:CurveDocument)=>void;t:(en:string,ru:string)=>string;
};
const defaults:Forecast={players:1000,retryPercent:80,maxAttempts:3,attemptSeconds:90,initial:10,cost:1,reward:1};
const fmt=(x:number)=>String(Math.round(x*10)/10);
const pct=(x:number)=>percent(x)+'%';

export function DifficultyStudy({doc,project,operation,request,draft,dirty,saved,edit,t,number}:Props) {
  const [server,useServerReport]=useState(false);
  const [values,set]=useState({...defaults,...draft.forecast});
  const [source,choose]=useState('target'),[raw,input]=useState('');
  const [result,show]=useState<Result>(),[confirm,ask]=useState('');
  const [id,name]=useState(''),[percentB,setShare]=useState(50);
  const test=doc.experiment;
  const locked=!!test||!!doc.canRollback;
  useEffect(()=>{set({...defaults,...draft.forecast});},[draft.forecast]);
  useEffect(()=>{input('');choose('target');name('');},[doc]);
  useEffect(()=>{show(undefined);ask('');},[draft,doc,values,raw,source,id,percentB,server]);
  const field=(key:keyof Forecast,label:string,max:number,min=0)=>
    <label>{label}{number(label,values[key],v=>set({...values,[key]:v}),max,min)}</label>;
  const change=(action:string,label:string,disabled=false)=>
    <StudioButton size="sm" disabled={disabled} onClick={()=>{
      if(confirm!==action){ask(action);return;}
      void request(async()=>{
        const params=action==='start'?{id,percentB,spec:draft}:{};
        saved(await operation<CurveDocument>(project,'experiment',{...params,action,expectedVersion:doc.version}));
      });
    }}>{confirm===action?t('Confirm · ','Подтвердить · ')+label:label}</StudioButton>;
  const observed=server||!!raw.trim();
  const run=()=>request(async()=>{
    let params:Record<string,unknown>={spec:draft};
    show(undefined);
    if(server) params={server:true,expectedVersion:doc.version};
    else if(observed){
      const data=JSON.parse(raw);
      if(!data||typeof data.experimentId!=='string'||!Array.isArray(data.rows)||Object.keys(data).length!==2||
          data.rows.some((r:unknown)=>!r||typeof r!=='object'||Object.keys(r).sort().join()!=='arm,firstLosses,level,players'))
        throw Error(t('Use aggregate counts only.','Вставьте только сводные счётчики.'));
      params={expectedVersion:doc.version,rows:data.rows,experimentId:data.experimentId};
    }
    show(await operation<Result>(project,'study',{...params,forecast:values,source}));
  });
  const advice={ease:t('Ease','Упростить'),harden:t('Harden','Усложнить'),hold:t('Hold','Оставить'),insufficient:t('Small sample','Мало данных')};
  const totals=result?.totals;
  return <div className="dc-profiles dc-study">
    <details>
      <summary>{t('Campaign forecast','Прогноз кампании')}{test?' · A/B '+test.id:''}</summary>
      <p>{t('Each retry uses the same loss rate. A win grants the reward once.','Вероятность поражения при повторе та же. Награда выдаётся один раз за победу.')}</p>
      <div className="dc-fields">
        {field('players',t('Players','Игроки'),10000000,1)}
        {field('retryPercent',t('Retry %','Повтор %'),100)}
        {field('maxAttempts',t('Attempt limit','Лимит попыток'),20,1)}
        {field('attemptSeconds',t('Sec / attempt','Секунд на попытку'),86400,1)}
        {field('initial',t('Starting funds','Запас'),1000000)}
        {field('cost',t('Cost per try','Цена попытки'),1000000)}
        {field('reward',t('Win reward','За победу'),1000000)}
      </div>
      <label>{t('Loss rate','Доля поражений')}<StudioSelect value={source} onChange={e=>choose(e.target.value)}>
        <option value="target">{t('Target midpoint','Середина цели')}</option>
        <option value="measured">{t('Measured presets','Замеры пресетов')}</option>
        <option value="A">{t('First attempts · A','Первые попытки · A')}</option>
        {test&&<option value="B">{t('First attempts · B','Первые попытки · B')}</option>}
      </StudioSelect></label>
      <StudioCheckbox label={t('Use server report','Сводка с сервера')} checked={server} onChange={e=>useServerReport(e.target.checked)}/>
      {server?<p>{t('Read the latest snapshot for this saved plan, up to 24 hours old. Forecasting A or B requires 30 players per level.','Берём сводку для сохранённого плана за последние сутки. Для прогноза по A или B нужно 30 игроков на каждом уровне.')}</p>:<details>
        <summary>{t('First attempts · JSON','Первые попытки · JSON')}</summary>
        <p>{t('Use the saved plan. A or B forecasts need 30 players per level. Counts stay out of the project.','Используется сохранённый план. Для прогноза по A или B нужно 30 игроков на каждом уровне. Счётчики в проект не записываются.')}</p>
        <StudioTextarea aria-label={t('Aggregate counts','Сводные данные')} rows={4} value={raw} onChange={e=>input(e.target.value)}
          placeholder={JSON.stringify({experimentId:test?.id??'',rows:[{level:1,arm:'A',players:100,firstLosses:20}]})}/>
      </details>}
      {observed&&!doc.spec&&<p>{t('Save the plan first.','Сначала сохраните план.')}</p>}
      {observed&&dirty&&<p>{t('Save or discard edits before comparing.','Сохраните или сбросьте правки перед сравнением.')}</p>}
      <div className="dc-row">
        <StudioButton size="sm" variant="primary" disabled={observed&&(dirty||!doc.spec)} onClick={run}>{server?t('Refresh report','Обновить сводку'):t('Forecast','Рассчитать')}</StudioButton>
        {!locked&&<StudioButton size="sm" onClick={()=>edit({...draft,forecast:values})}>{t('Keep settings in draft','Запомнить в черновике')}</StudioButton>}
      </div>
      {totals&&result&&<>
        {result.capturedAt&&<small>{t('Server snapshot','Сводка сервера')} · {new Date(result.capturedAt*1000).toISOString().replace('T',' ').slice(0,19)} UTC</small>}
        <p className="dc-advice" role="status">{t('Expected finishers','Дойдут до финала')} · <b>{fmt(totals.completed)} / {values.players}</b>
          {' · '}{pct(totals.completed/values.players)} · {fmt(totals.secondsPerPlayer/60)} {t('min per player','мин на игрока')}</p>
        <p>{t('Retries','Повторы')} {fmt(totals.retries)} · {t('Stopped','Прекратили')} {fmt(totals.exited)} · {t('Cannot pay','Не хватит средств')} {fmt(totals.blocked)} · {t('Shortfall','Дефицит')} {fmt(totals.deficit)}</p>
        <div className="dc-list"><table>
          <thead><tr>{['№',t('Loss','Пораж.'),t('Passed','Прошли'),t('Retries','Повторы'),t('Out','Ушли'),t('Blocked','Без средств'),t('Short','Дефицит'),t('Min','Мин')].map(col=><th key={col}>{col}</th>)}</tr></thead>
          <tbody>{result.levels.map(l=><tr key={l.level}><td>{l.level}</td><td>{pct(l.rate)}</td>
            {[l.completed,l.retries,l.exited,l.blocked,l.deficit,l.seconds/60].map((n,i)=><td key={i} className={i===3&&n>0?'dc-measured':''}>{fmt(n)}</td>)}</tr>)}</tbody>
        </table></div>
        {observed&&<>
          <p>{t('Observed losses · 95% Wilson intervals per group','Факт · 95% интервалы Уилсона для каждой группы')}</p>
          <div className="dc-list">{result.levels.map(l=>Object.entries(l.observed).map(([arm,o])=>
            <div className="dc-focus" key={arm+l.level}><b>#{l.level} · {arm}</b>{pct(o.rate)} ({o.interval.map(pct).join('–')}, n={o.players})
              {' · '}{t('Target','Цель')} {[...new Set(l.target.map(pct))].join('–')} · {advice[o.signal]}</div>))}</div>
        </>}
      </>}
    </details>
    <details>
      <summary>{t('Plan experiment','Эксперимент с планом')} · {test?'A/B · '+test.percentB+'% B':doc.canRollback?t('B applied','Применён B'):'A/B'}</summary>
      {locked?<><p>{dirty?t('Discard changes to manage the experiment.','Сбросьте правки для управления экспериментом.'):
        test?t('A remains the baseline. Review results before promoting B.','A остаётся исходным планом. Проверьте результаты перед принятием B.'):
        t('Finish to release the saved copy of A.','Завершение удалит резервную копию A.')}</p>
        {test&&<div className="dc-list">{test.variant.presets.map((b,i)=><div key={i}>#{i+1} · A {doc.presets?.[i]} → B {b}</div>)}</div>}
        <div className="dc-row">{test?change('promote',t('Apply B','Принять B'),dirty):change('finish',t('Finish','Завершить'),dirty)}
          {change('rollback',t('Restore A','Вернуть A'),dirty)}</div></>:
        <><p>{t('Save A with measurements. Edit a draft B with the same level count. The game server assigns players.','Сохраните A с замерами. Измените черновик B, сохранив число уровней. Игроков распределяет сервер игры.')}</p>
          <div className="dc-fields">
            <label>ID<StudioInput maxLength={64} value={id} onChange={e=>name(e.target.value)}/></label>
            <label>B % {number('B %',percentB,setShare,99,1)}</label>
          </div>
          {change('start',t('Start A/B','Начать A/B'),!dirty||!id||!doc.presets?.length||!draft.presets.length)}
        </>}
    </details>
  </div>;
}
