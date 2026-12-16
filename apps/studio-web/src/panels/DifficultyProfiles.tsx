import {useEffect,useRef,useState, type ReactNode} from 'react';
import {StudioButton,StudioCheckbox,StudioInput,StudioSelect} from '../ui';
import {count,compareSamples,templateCurve,withStage,options,parseGrid,sameGrid,type Parameter,type Settings,type Spec,type Policy} from './difficulty';

type Named={id:string;en:string;ru:string};
type Catalog={
  templates:(Named&{descriptionEn:string;descriptionRu:string;values:number[]})[];
  profiles:(Named&{observation:Record<string,number>})[];
  opponents:string[];
};
type HeroStart={type:string;initialLevel:number;level:number;xp:number;initialMaxHp:number;maxHp:number;armor:number};
type Trial={revision:string;outcomes:string[];heroes?:HeroStart[][]};
type Advice={powerPercent:number;settings?:Settings;target:number;base:number;offset:number;preset:string|null;cue:string;hint:boolean;resource:boolean;
  offerEasy:boolean;excluded:boolean;calibrated:boolean;matchmakingOnly:boolean;state:{lastTick:number}};
type Props={project:string;s:Spec;edit:(s:Spec)=>void;t:(en:string,ru:string)=>string;
  operation:<T>(project:string,op:string,params?:Record<string,unknown>)=>Promise<T>;
  number:(label:string,value:number,set:(n:number)=>void,max:number,min:number,step?:number)=>ReactNode};
const baseline={levelPercent:100,powerPercent:100,ratingGap:0,wins:6,games:10,failures:0,performance:500,pressure:500};
const defaults=[40,20,20,15,5];
const factors=['equipment','skills','team','economy','form'];
const metricDefaults=()=>Object.fromEntries(factors.map(k=>[k,[100,100]]));
const gridText=(s:Spec)=>s.tuning?Object.fromEntries(options.map(key=>[key,s.tuning?.[key]?.join(', ')??''])):{hpPercent:'80, 120'};

export function parameterName(key:Parameter,t:Props['t']) {
  return {hpPercent:t('Starting HP %','Стартовые HP %'),thinkTicks:t('AI interval, ticks','Шаг ИИ, тики'),
    waveCountPercent:t('Wave size %','Размер волны %'),waveIntervalPercent:t('Wave timing %','Время волн %'),
    rewardPercent:t('Bounty %','Награда %')}[key];
}

export function DifficultyProfiles({project,s,edit,t,number,operation}:Props) {
  const [catalog,setCatalog]=useState<Catalog>();
  const [id,choose]=useState('classic'),[player,select]=useState('average');
  const [length,resize]=useState(count(s)),[level,seek]=useState(1),[from,begin]=useState(1);
  const [seeds,repeat]=useState(1),[progress,show]=useState(0),[running,run]=useState(false);
  const [heroLevel,setHeroLevel]=useState(0);
  const [search,enable]=useState(!!s.tuning),[choices,change]=useState<Partial<Record<Parameter,string>>>(()=>gridText(s));
  const [comparison,compare]=useState(0),[composite,combine]=useState(false),[build,configure]=useState(metricDefaults);
  const [roster,setRoster]=useState<{player:string;level:number;starts:HeroStart[][]}>();
  const heroes=roster?.player===player&&roster.level===heroLevel?roster.starts:undefined;
  const setHeroes=(starts?:HeroStart[][])=>setRoster(starts?{player,level:heroLevel,starts}:undefined);
  const [inspecting,inspect]=useState(false);
  const [message,report]=useState<{spec:Spec;text:string}>(),[error,fail]=useState('');
  const [obs,setObs]=useState<Record<string,number>>(baseline),[ranked,rank]=useState(false);
  const [advice,setAdvice]=useState<Advice>(),[waiting,wait]=useState(false);
  const job=useRef(0),probe=useRef(0);
  useEffect(()=>{
    let active=true;
    void operation<Catalog>(project,'catalog').then(c=>{if(active)setCatalog(c);}).catch(e=>{if(active)fail(String(e));});
    return ()=>{active=false;};
  },[project,operation]);
  useEffect(()=>{
    inspect(false);resize(count(s));seek(n=>Math.min(n,count(s)));begin(n=>Math.min(n,count(s)));run(false);
    return ()=>{job.current++;};
  },[s,project]);
  useEffect(()=>{enable(!!s.tuning);change(gridText(s));},[s.tuning,project]);
  useEffect(()=>{
    const stage=s.cohorts?.find(c=>c.from===from)??(from===1?s:undefined);
    setHeroLevel(stage?.heroLevel??0);
    compare(stage?.presets[0]?.comparison?.heroLevel??0);
    const saved=catalog?.profiles.find(p=>p.id===stage?.profile);
    if(saved){select(saved.id);setObs({...baseline,...saved.observation});}
  },[from,s.heroLevel,s.profile,s.cohorts,project,catalog]);
  useEffect(()=>{
    setAdvice(undefined);wait(false);
    return ()=>{probe.current++;};
  },[s,project,level,ranked,player]);
  useEffect(()=>{
    if(!catalog||!s.curve)return;
    const points=JSON.stringify(s.curve);
    const match=catalog.templates.find(v=>points===JSON.stringify(templateCurve(s,v.values,count(s),v.id==='stairs').curve));
    if(match)choose(match.id);
  },[s.curve,catalog]);
  if(!catalog) return error?<span role="alert">{error}</span>:null;
  const {templates,profiles,opponents}=catalog;
  const name=(v:Named)=>t(v.en,v.ru);
  const template=templates.find(v=>v.id===id)!;
  const example=templateCurve(s,template.values,length,id==='stairs');
  const current=JSON.stringify(example.curve)===JSON.stringify(s.curve);
  const title=(key:string)=>{const entry=profiles.find(v=>v.id===key);return entry?name(entry):key;};
  const policy=s.policy??{mode:'off'}, mode=policy.mode, weights=policy.weights??defaults;
  const update=(patch:Partial<Policy>)=>edit({...s,policy:{...policy,...patch}});
  const modes=[
    ['off',t('Fixed','Без адаптации'),t('Use the authored curve.','Используется заданная кривая.')],
    ['level',t('Player level','Уровень игрока'),t('Compare player level with the recommended level.','100% означает рекомендованный уровень. Переросли его на 10% — цель вырастет на 5 п. п.')],
    ['power',t('Build power','Прокачка'),t('Offset part of the power gap so upgrades still matter.','Учитывает часть разницы в силе, сохраняя пользу прокачки. Норма равна 100%.')],
    ['winRate',t('Recent win rate','Винрейт'),t('Compare recent wins with expected wins once enough matches are available.','Сравнивает долю побед с ожидаемой. До минимального числа матчей поправка равна нулю.')],
    ['rating',t('Skill rating','Рейтинг'),t('Use the player rating minus the reference rating.','Каждые 100 очков разницы между рейтингом игрока и эталоном дают 5 п. п.')],
    ['assistance',t('Retry assistance','Помощь при поражениях'),t('Suggest a hint at 3 losses, resources at 4, relief at 5 and 7, easy mode at 10.','После 3 поражений предложить подсказку, 4 — ресурсы, 5 и 7 — снизить сложность, 10 — предложить лёгкий режим.')],
    ['performance',t('Performance','Результативность'),t('Score health, time, resources and losses in the game. 500 is neutral.','Игра оценивает здоровье, время, ресурсы и потери. 500 из 1000 — норма.')],
    ['director',t('AI director','ИИ-директор'),t('Suggest rest at 800 pressure or a challenge at 200. Cues have a three-checkpoint cooldown.','От 800 единиц напряжения предлагает передышку, до 200 — испытание. Пауза между сигналами составляет три шага.')],
    ['smart',t('Weighted blend','Умный баланс'),t('Blend signals with the base curve. Weights must total 100%.','Сочетает сигналы с исходной кривой. Сумма весов должна быть 100%.')]
  ];
  const clamp=(v:number,min:number,max:number)=>Math.max(min,Math.min(max,Math.round(v)));
  const field=(title:string,value:number,set:(n:number)=>void,max=1000,min=0,unit=1)=>
    <label key={title}>{title}{number(title,value/unit,n=>set(clamp(n*unit,min,max)),max/unit,min/unit,1/unit)}</label>;
  const metric=(key:string,title:string,max=1000,min=0)=>field(title,obs[key],v=>setObs({...obs,[key]:v}),max,min);
  const playerPicker=<label>{t('Virtual player','Виртуальный игрок')}
    <StudioSelect aria-label={t('Virtual player','Виртуальный игрок')} value={player} onChange={e=>{
      const next=profiles.find(v=>v.id===e.target.value)!;
      setHeroes(undefined);select(next.id);setObs({...baseline,...next.observation});
    }}>{profiles.map(v=><option key={v.id} value={v.id}>{name(v)}</option>)}</StudioSelect></label>;
  const hasWins=mode==='smart'||mode==='winRate', hasPower=mode==='smart'||mode==='power';
  async function evaluate() {
    const n=++probe.current;
    wait(true);fail('');
    try {
      const {powerPercent,...other}=obs;
      const observation=hasPower&&composite?{...other,ranked,build}:{...other,ranked,powerPercent};
      const result=await operation<Advice>(project,'evaluate',{spec:s,level,observation,
        checkpoint:(advice?.state.lastTick??0)+1,state:advice?.state});
      if(n===probe.current)setAdvice(result);
    } catch(e){if(n===probe.current){fail(String(e));setAdvice(undefined);}}
    finally{if(n===probe.current)wait(false);}
  }
  const progression=heroLevel?{heroLevel}:{};
  const stageLabel=(level?:number)=>level?' · '+t('Hero Lv. ','Герой ур. ')+level:'';
  async function previewHeroes() {
    const n=++job.current;
    inspect(true);fail('');setHeroes(undefined);
    try {
      const result=await operation<Trial>(project,'trial',{
        profile:player,preset:'normal',previewOnly:true,...progression});
      if(n===job.current)setHeroes(result.heroes);
    } catch(e){if(n===job.current)fail(String(e));}
    finally{if(n===job.current)inspect(false);}
  }
  const grid=search?parseGrid(choices):undefined;
  const total=seeds*(search?grid?.size??0:opponents.length)*(comparison?4:2);
  const compatible=sameGrid(s.tuning,grid?.tuning)&&(search||opponents.length===s.presets.length&&
    opponents.every((id,i)=>s.presets[i].id===id));
  async function measure() {
    const n=++job.current;
    const rounds:string[][][]=[];
    let revision:string|undefined;
    run(true);show(0);report(undefined);fail('');setHeroes(undefined);
    try {
      const tuning=grid?.tuning;
      const ids=tuning?Object.keys((await operation<{settings:Record<string,Settings>}>(
        project,'catalog',{tuning})).settings):opponents;
      if(n!==job.current)return;
      const builds=comparison?[progression,{heroLevel:comparison}]:[progression];
      for(let seed=1;seed<=seeds;seed++) {
        const round:string[][]=[];
        for(const start of builds)for(const preset of ids) {
          const result=await operation<Trial>(project,'trial',{profile:player,preset,seed,...start,tuning});
          if(n!==job.current)return;
          revision??=result.revision;
          if(!revision||revision!==result.revision)
            throw new Error(t('Map or rules changed. Restart calibration.','Карта или правила изменились. Запустите подбор заново.'));
          if(seed===1&&round.length===0)setHeroes(result.heroes);
          round.push(result.outcomes);show(v=>v+2);
        }
        rounds.push(round);
      }
      const {samples,dropped}=compareSamples(ids,rounds,comparison);
      const results=samples.map(p=>p.id+' '+p.losses+'/'+p.matches).join(' · ');
      const text=t('Losses','Поражения')+' · '+results+' · '+t('Seeds excluded','Пропущено серий')+' '+dropped;
      if(!samples[0].matches) throw new Error(t('No complete series. Check draws and timeouts.','Нет полных серий. Проверьте ничьи и тайм-ауты.'));
      const spec=withStage(s,{from,profile:player,presets:samples,...progression},tuning);
      report({spec,text});edit(spec);
    } catch(e){if(n===job.current)fail(String(e));}
    finally{if(n===job.current)run(false);}
  }
  const stages=s.cohorts??[];
  const invalidStage=from>1&&(!compatible||stages.length>=9&&!stages.some(c=>c.from===from));
  const signals=advice&&[advice.matchmakingOnly&&t('Matchmaking only','Только подбор соперников'),
    advice.excluded&&t('Excluded','Исключён'),hasWins&&!advice.calibrated&&t('Too few games','Мало матчей'),
    advice.hint&&t('Hint','Подсказка'),advice.resource&&t('Resources','Ресурсы'),advice.offerEasy&&t('Offer easy mode','Предложить лёгкий режим'),
    advice.cue==='rest'&&t('Rest','Передышка'),advice.cue==='challenge'&&t('Challenge','Испытание')].filter(Boolean);
  return <div className="dc-profiles">
    <div className="dc-pickers">
      <label>{t('Curve preset','Пресет кривой')}
        <StudioSelect aria-label={t('Curve preset','Пресет кривой')} value={id} onChange={e=>choose(e.target.value)}>
          {templates.map(v=><option key={v.id} value={v.id}>{name(v)}</option>)}
        </StudioSelect></label>
      {field(t('Levels','Уровней'),length,resize,1024,1)}
      <StudioButton size="sm" onClick={()=>edit(example)}>{current?t('Applied','Выбран'):t('Use preset','Взять пресет')}</StudioButton>
    </div>
    <p>{t(template.descriptionEn,template.descriptionRu)}</p>
    <div className="dc-row"><small>{current?t('First-attempt losses','Поражения с первой попытки'):t('Preset preview','Предпросмотр пресета')}</small>
      <strong className="dc-goal">{[0,5,10].map(i=>template.values[i]+'%').join(' → ')}</strong></div>
    <details><summary>{t('Adaptation','Адаптация')} · {modes.find(v=>v[0]===mode)?.[1]}</summary>
      <label>{t('Mode','Режим')}<StudioSelect aria-label={t('Mode','Режим')} value={mode} onChange={e=>update({mode:e.target.value})}>
        {modes.map(([key,label])=><option key={key} value={key}>{label}</option>)}
      </StudioSelect></label>
      <p>{modes.find(v=>v[0]===mode)?.[2]}</p>
      {mode!=='off'&&<>
        <div className="dc-fields">
          {field(t('Ease, pp','Легче, п. п.'),policy.ease??250,ease=>update({ease}),500,0,10)}
          {field(t('Harder, pp','Сложнее, п. п.'),policy.harden??200,harden=>update({harden}),500,0,10)}
          {field(t('Step, pp','Шаг, п. п.'),policy.step??50,step=>update({step}),500,1,10)}
          {hasPower&&field(t('Power share %','Учёт силы %'),policy.powerShare??600,powerShare=>update({powerShare}),1000,0,10)}
          {hasWins&&field(t('Min games','Мин. матчей'),policy.minGames??10,minGames=>update({minGames}),1000,1)}
        </div>
        {mode==='smart'&&<div className="dc-fields">
          {[t('Base','Кривая'),t('Power','Сила'),t('Score','Оценка'),t('Wins','Победы'),t('Retries','Повторы')].map((label,i)=>
            field(label+' %',weights[i],v=>update({weights:weights.map((w,j)=>i===j?v:w)}),100))}
        </div>}
        <label>{t('Excluded levels, comma separated','Исключить уровни через запятую')}
          <StudioInput key={JSON.stringify(policy.excluded)} defaultValue={policy.excluded?.join(', ')} onBlur={e=>{
            const text=e.currentTarget.value.trim();
            const excluded=text?[...new Set(text.split(',').map(Number))]:[];
            if(excluded.some(n=>!Number.isInteger(n)||n<1||n>count(s))){
              fail(t('Check excluded levels','Проверьте номера исключённых уровней'));
              e.currentTarget.value=policy.excluded?.join(', ')??'';return;
            }
            if(String(excluded)!==String(policy.excluded??[]))update({excluded});
          }}/>
        </label>
        <h4>{t('Checkpoint preview','Проверка на контрольной точке')}</h4>
        <fieldset disabled={waiting}>{playerPicker}
          {hasPower&&<StudioCheckbox label={t('Calculate power from metrics','Рассчитать силу по показателям')}
            checked={composite} onChange={e=>{combine(e.target.checked);setAdvice(undefined);}}/>}
          {hasPower&&composite&&<>
            <small>{t('Use the same units for actual and reference. Include upgrades in equipment and talents in skills.',
              'Факт и эталон задаются в одинаковых единицах. Учитывайте улучшения экипировки и изученные таланты.')}</small>
            <div className="dc-build"><span/><small>{t('Actual','Факт')}</small><small>{t('Reference','Эталон')}</small>
              {factors.map((key,i)=>{
                const label=[t('Gear','Экипировка'),t('Skills','Навыки'),t('Team','Команда'),t('Economy','Экономика'),t('Recent form','Результаты')][i];
                return <div key={key}><span>{label} {[30,20,25,15,10][i]}%</span>
                  {[0,1].map(j=><div key={j}>{number(label+' '+(j?t('reference','эталон'):t('actual','факт')),build[key][j],
                    value=>configure({...build,[key]:build[key].map((x,k)=>k===j?clamp(value,j,1e9):x)}),1e9,j)}</div>)}
                </div>;
              })}
            </div>
          </>}
          <div className="dc-fields">
            {field(t('Test level','Этап'),level,seek,count(s),1)}
            {mode==='level'&&metric('levelPercent',t('Level %','Уровень %'))}
            {hasPower&&!composite&&metric('powerPercent',t('Power %','Сила %'))}
            {hasWins&&metric('wins',t('Wins','Победы'),1000000)}
            {hasWins&&metric('games',t('Games','Матчи'),1000000)}
            {mode==='rating'&&metric('ratingGap',t('Rating gap','Δ рейтинга'),10000,-10000)}
            {(mode==='smart'||mode==='assistance')&&metric('failures',t('Loss streak','Поражений подряд'),1000000)}
            {['smart','performance','director'].includes(mode)&&metric('performance',t('Score','Оценка'))}
            {mode==='director'&&metric('pressure',t('Pressure','Напряжение'))}
          </div>
          <StudioCheckbox label={t('Ranked PvP','Рейтинговый PvP')} checked={ranked} onChange={e=>rank(e.target.checked)}/>
          <div className="dc-row">
            <StudioButton size="sm" onClick={evaluate}>{advice?t('Next checkpoint','Следующий шаг'):t('Calculate','Рассчитать')}</StudioButton>
            {advice&&<StudioButton size="sm" onClick={()=>setAdvice(undefined)}>{t('Reset','Сначала')}</StudioButton>}
          </div>
        </fieldset>
        {advice&&<p role="status" className="dc-advice">{hasPower&&composite&&<>{t('Power','Сила')} {advice.powerPercent}% · </>}{advice.base/10}% → {advice.target/10}% · {advice.preset??'—'} {signals?.join(' · ')}</p>}
      </>}
    </details>
    <details><summary>{t('Bot calibration','Подбор по матчам ботов')}</summary>
      <p>{t('The bot plays both starts. Choose its play style and starting hero level independently.',
        'Бот играет за обе стороны. Стиль игры и стартовый уровень героя задаются отдельно.')}</p>
      <fieldset disabled={running||inspecting}>{playerPicker}
        <div className="dc-fields">
          {field(t('From level','С уровня'),from,n=>{begin(n);setHeroes(undefined);},count(s),1)}
          {field(t('Seeds','Число серий'),seeds,repeat,256,1)}
          {field(t('Hero level','Уровень героя'),heroLevel,v=>{setHeroLevel(v);setHeroes(undefined);fail('');},255)}
          {field(t('Compare level','Сравнить с ур.'),comparison,compare,255)}
        </div>
        <small>{t('0 keeps map defaults. Higher values use project XP rules for all starting heroes on the bot’s side.',
          '0 сохраняет настройки карты. Для остальных значений все стартовые герои бота получают опыт по правилам проекта.')}</small>
        <small>{t('Comparison runs the same seeds at a second hero level. 0 disables it.',
          'Для сравнения повторяем те же матчи с другим уровнем героя. 0 отключает сравнение.')}</small>
        {!!comparison&&comparison===heroLevel&&<span role="alert">{t('Choose different levels.','Выберите разные уровни.')}</span>}
        <StudioButton size="sm" loading={inspecting} onClick={previewHeroes}>{t('Check both starts','Проверить оба старта')}</StudioButton>
        {heroes&&<div className="dc-rosters">{heroes.map((side,i)=><div key={i}>
          <strong>{t('Start','Старт')} {i+1}</strong>
          {!side.length&&<p>{t('No starting heroes','Нет стартовых героев')}</p>}
          {side.map((h,k)=><p key={k}>{h.type} · {t('Lv.','Ур.')} {h.initialLevel} → {h.level} · XP {h.xp}
            <br/>HP {h.initialMaxHp} → {h.maxHp} · {t('Armor','Броня')} {h.armor}</p>)}
        </div>)}</div>}
        <StudioCheckbox label={t('Parameter search','Автоподбор параметров')} checked={search} onChange={e=>enable(e.target.checked)}/>
        {search&&<>
          <small>{t('Allowed values, separated by commas. Blank leaves a parameter unchanged. Percentages 10–300, AI interval 1–3600 ticks.',
            'Введите разрешённые значения через запятую. Пустое поле оставляет параметр без изменений. Проценты от 10 до 300, шаг ИИ от 1 до 3600 тиков.')}</small>
          <div className="dc-fields dc-options">{options.map(key=><label key={key}>{parameterName(key,t)}
            <StudioInput aria-label={parameterName(key,t)} value={choices[key]??''} placeholder="—"
              onChange={e=>change({...choices,[key]:e.target.value})}/></label>)}</div>
          {grid?<strong>{t('Combinations','Сочетаний')} · {grid.size}</strong>:
            <span role="alert">{t('Use distinct integers for 2–32 combinations.','Задайте разные целые числа для 2–32 сочетаний.')}</span>}
        </>}
        {from===1&&!compatible&&stages.length>0&&<span role="alert">{t('A new grid replaces all measured stages.','Новый набор параметров заменит замеры всех этапов.')}</span>}
        {invalidStage&&<small>{t('Measure level 1 first. Up to 10 stages.','Сначала измерьте с уровня 1. Доступно до 10 этапов.')}</small>}
        <small>{t('Replaces draft measurements for the stage. Editing cancels a run.','Заменит замеры этапа в черновике. Правки остановят расчёт.')}</small>
        <StudioButton size="sm" disabled={invalidStage||!total||!!comparison&&comparison===heroLevel} onClick={measure}>{t('Run matches','Запустить матчи')} · {total}</StudioButton>
      </fieldset>
      {running&&<div className="dc-row">{progress} / {total}
        <StudioButton size="sm" onClick={()=>{job.current++;run(false);report({spec:s,text:t('Stopped','Остановлено')});}}>{t('Stop','Остановить')}</StudioButton></div>}
      {message?.spec===s&&<p role="status">{message.text}</p>}
      {s.presets.length>1&&s.presets.every(p=>p.matches&&p.losses/p.matches===s.presets[0].losses/s.presets[0].matches)&&
        <span role="alert">{t('No measurable difference. Try more seeds or another map.','Различий нет. Увеличьте число серий или смените карту.')}</span>}
      {s.profile&&<p>1 · {title(s.profile)}{stageLabel(s.heroLevel)}</p>}
      {stages.map(c=><div className="dc-row" key={c.from}>{c.from} · {title(c.profile)}{stageLabel(c.heroLevel)} · {c.presets.map(p=>p.losses+'/'+p.matches).join(' · ')}
        <StudioButton size="sm" onClick={()=>edit({...s,cohorts:stages.filter(v=>v!==c)})}>{t('Remove stage','Убрать этап')}</StudioButton>
      </div>)}
    </details>
    {error&&<span role="alert">{error}</span>}
  </div>;
}
