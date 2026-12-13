import { useEffect, useState } from 'react';
import { invoke, nativeConnected, onNativeEvent } from '../bridge';
import { StudioSection, StudioField, StudioSelect, StudioInput, StudioAlert } from '../ui';
import type { RenderLightingSettings, RenderLightingPatch, HybridAoSceneSettings, LocalShadowSettings } from '../types';
import { hybridAoEdit } from './hybridAoPatch';

export default function RenderLightingControls({ projectPath }: { projectPath: string }) {
  const [settings, setSettings] = useState<RenderLightingSettings | null>(null);
  const [error, setError] = useState('');
  const [status, setStatus] = useState('Waiting for native viewport…');
  const [busy, setBusy] = useState(false);
  const [revision, setRevision] = useState(0);
  useEffect(() => onNativeEvent((event, payload) => {
    if (event === 'lighting.status' && payload && typeof payload === 'object' && 'message' in payload)
      setStatus(String(payload.message));
    if (event === 'document.changed' || event === 'workspace.changed') setRevision(n => n + 1);
  }), []);
  useEffect(() => {
    let cancelled = false;
    setSettings(null);
    if (!projectPath || !nativeConnected()) return;
    void invoke('studio.renderLighting', {}).then(value => {
      if (!cancelled) { setSettings(value); setError(''); }
    }).catch(reason => { if (!cancelled) setError(String(reason)); });
    return () => { cancelled = true; };
  }, [projectPath, revision]);
  const update = async (patch: RenderLightingPatch) => {
    if (busy || !settings) return;
    setBusy(true);
    try { setSettings(await invoke('studio.renderLightingSet', { patch })); setError(''); }
    catch (reason) { setError(String(reason)); }
    finally { setBusy(false); }
  };
  const ao = settings?.hybridAo;
  const shadows = settings?.localShadows;
  const updateShadows = (patch: Partial<LocalShadowSettings>) => void update({localShadows:patch});
  const updateAo = (patch: Partial<HybridAoSceneSettings>) => {
    if (ao) void update(hybridAoEdit(patch));
  };
  return <StudioSection title="GI and direct lighting">
    {error && <StudioAlert tone="danger">{error}</StudioAlert>}
    {!settings ? <StudioAlert>Open a native project to configure lighting.</StudioAlert> : <>
      <StudioField label="Indirect lighting" htmlFor="render-indirect">
        <StudioSelect id="render-indirect" value={settings.indirect} disabled={busy}
          onChange={event => void update({ indirect: event.target.value as RenderLightingSettings['indirect'] })}>
          <option value="off">Off</option><option value="auto">Automatic GPU / CPU</option>
          <option value="cpu">CPU probes</option><option value="gpu">GPU probes</option>
        </StudioSelect>
      </StudioField>
      <StudioField label="Direct lighting" htmlFor="render-direct">
        <StudioSelect id="render-direct" value={settings.direct} disabled={busy}
          onChange={event => void update({ direct: event.target.value as RenderLightingSettings['direct'] })}>
          <option value="legacy">Standard</option><option value="luma">Luma</option>
        </StudioSelect>
      </StudioField>
      <StudioField label="Luma quality" htmlFor="render-quality">
        <StudioSelect id="render-quality" value={settings.quality} disabled={busy}
          onChange={event => void update({ quality: event.target.value as RenderLightingSettings['quality'] })}>
          <option value="balanced">Balanced</option><option value="high">High</option><option value="ultra">Ultra</option><option value="exact">Exact (no noise)</option>
        </StudioSelect>
      </StudioField>
      {([['probes','Probes per axis',4,16,1],['layers','Probe layers',2,8,1],
        ['spacing','Probe spacing',.25,64,.25],['samples','Rays per probe',8,64,1],
        ['distance','Ray distance',1,256,1],['cpuBudgetMs','CPU budget (ms)',.1,20,.1]] as const).map(([key,label,min,max,step]) =>
        <StudioField key={key} label={label} htmlFor={'render-'+key}>
          <StudioInput key={String(settings[key])} id={'render-'+key} type="number" defaultValue={settings[key]}
            min={min} max={max} step={step} disabled={busy || settings.indirect === 'off'}
            onBlur={event => {
              const value=event.target.valueAsNumber;
              if (Number.isFinite(value) && value !== settings[key]) void update({ [key]: value });
            }} onKeyDown={event => { if(event.key === 'Enter') event.currentTarget.blur(); }}/>
        </StudioField>)}
      {shadows && <StudioSection title="Luma local shadows">
        <StudioField label="Default shadow mode" htmlFor="local-shadow-mode">
          <StudioSelect id="local-shadow-mode" value={shadows.mode} disabled={busy || settings.direct!=='luma'}
            onChange={event=>updateShadows({mode:event.target.value as LocalShadowSettings['mode']})}>
            <option value="rayTraced">Ray traced (default)</option><option value="auto">Auto</option>
            <option value="hybrid">Hybrid VSM / BVH</option><option value="vsm">VSM with BVH fallback</option>
            <option value="off">Off</option>
          </StudioSelect>
        </StudioField>
        {settings.direct==='luma' && <>
          <StudioAlert>Experimental: only a complete matching opaque preview caster domain can use virtual maps. Other scenes and missing pages keep BVH shadows. Individual lights can override the default.</StudioAlert>
          <StudioField label="Caster coverage" htmlFor="local-shadow-certified">
            <StudioSelect id="local-shadow-certified" value={shadows.certified?'yes':'no'} disabled={busy || settings.direct!=='luma'}
              onChange={event=>updateShadows({certified:event.target.value==='yes'})}>
              <option value="no">Not certified (ray fallback)</option>
              <option value="yes">Author certifies matching raster and BVH domains</option>
            </StudioSelect>
          </StudioField>
          <StudioField label="GPU shadow counters (debug)" htmlFor="local-shadow-diagnostics">
            <StudioSelect id="local-shadow-diagnostics" value={shadows.diagnostics?'on':'off'} disabled={busy || settings.direct!=='luma'}
              onChange={event=>updateShadows({diagnostics:event.target.value==='on'})}>
              <option value="off">Off (normal rendering)</option><option value="on">On (atomic instrumentation)</option>
            </StudioSelect>
          </StudioField>
          {([['faceBudget','Projection faces',1,16],['pageJobs','Page jobs per frame',0,32]] as const).map(([key,label,min,max])=>
            <StudioField key={key} label={label} htmlFor={'local-shadow-'+key}>
              <StudioInput key={String(shadows[key])} id={'local-shadow-'+key} type="number" defaultValue={shadows[key]}
                min={min} max={max} step={1} disabled={busy || settings.direct!=='luma'}
                onBlur={event=>{const n=event.target.valueAsNumber;if(Number.isInteger(n)&&n>=min&&n<=max&&n!==shadows[key])updateShadows({[key]:n});}}
                onKeyDown={event=>{if(event.key==='Enter')event.currentTarget.blur();}}/>
            </StudioField>)}
        </>}
      </StudioSection>}
      {ao && <StudioSection title="LumaWeave Hybrid AO">
        <StudioField label="Tracing" htmlFor="hybrid-ao-mode">
          <StudioSelect id="hybrid-ao-mode" value={ao.mode} disabled={busy}
            onChange={event => updateAo({ mode: event.target.value as HybridAoSceneSettings['mode'] })}>
            <option value="off">Off</option>
            <option value="auto">Automatic portable backend</option>
            <option value="software">Software tracing</option>
          </StudioSelect>
        </StudioField>
        {ao.mode !== 'off' && <>
          <StudioAlert>Requires certified material / numerical coverage. Complete finite scenes or certified streamed receiver regions are supported by the native host. Missing, planet or unsupported geometry may reject the view. Hardware RT is not automatically substituted.</StudioAlert>
          <StudioField label="Coverage declaration" htmlFor="hybrid-ao-certified">
            <StudioSelect id="hybrid-ao-certified" value={ao.certified ? 'yes' : 'no'} disabled={busy}
              onChange={event => updateAo({ certified: event.target.value === 'yes' })}>
              <option value="no">Not certified (disabled)</option>
              <option value="yes">Author certifies scene and numerical bounds</option>
            </StudioSelect>
          </StudioField>
          <StudioField label="Custom opaque providers" htmlFor="hybrid-ao-custom">
            <StudioSelect id="hybrid-ao-custom" value={ao.customSourcesCertified ? 'yes' : 'no'} disabled={busy}
              onChange={event => updateAo({ customSourcesCertified: event.target.value === 'yes' })}>
              <option value="no">Reject unverified custom sources</option>
              <option value="yes">Author certifies matching sources</option>
            </StudioSelect>
          </StudioField>
          <StudioField label="Opacity" htmlFor="hybrid-ao-alpha">
            <StudioSelect id="hybrid-ao-alpha" value={ao.alpha} disabled={busy}
              onChange={event => updateAo({ alpha: event.target.value as HybridAoSceneSettings['alpha'] })}>
              <option value="opaque">Opaque only</option><option value="cutout">Alpha cutouts</option>
              <option value="transmission">Scalar transmission</option>
            </StudioSelect>
          </StudioField>
          {ao.mode === 'auto' && ao.alpha === 'opaque' && <>
            <StudioField label="Native RT validation" htmlFor="hybrid-ao-nativeValidation">
              <StudioSelect id="hybrid-ao-nativeValidation" value={ao.nativeValidation ? 'on' : 'off'} disabled={busy}
                onChange={event => updateAo({ nativeValidation: event.target.value === 'on' })}>
                <option value="off">Off (ordinary Software AO)</option>
                <option value="on">Compare native and software rays</option>
              </StudioSelect>
            </StudioField>
            <StudioField label="Native-assisted AO (experimental)" htmlFor="hybrid-ao-nativeAssist">
              <StudioSelect id="hybrid-ao-nativeAssist" value={ao.nativeAssist ? 'on' : 'off'} disabled={busy || ao.nativeValidation}
                onChange={event => updateAo({ nativeAssist: event.target.value === 'on' })}>
                <option value="off">Off (ordinary Software AO)</option>
                <option value="on">Hardware hints + conservative BVH fallback</option>
              </StudioSelect>
            </StudioField>
            {ao.nativeAssist && !ao.nativeValidation && <StudioField label="Native-assisted selection" htmlFor="hybrid-ao-nativeAssistAdaptive">
              <StudioSelect id="hybrid-ao-nativeAssistAdaptive" value={ao.nativeAssistAdaptive ? 'auto' : 'forced'} disabled={busy}
                onChange={event => updateAo({ nativeAssistAdaptive: event.target.value === 'auto' })}>
                <option value="auto">Measured auto (software until faster)</option>
                <option value="forced">Force experimental assistance</option>
              </StudioSelect>
            </StudioField>}
            {(ao.nativeValidation || ao.nativeAssist) && <>
              <StudioAlert>Primary complete rigid opaque scene, hardware Metal/Vulkan, no temporal or regional AO. Validation takes priority and only compares raw evidence. Assisted mode accepts only independently proved nearest hits; every other ray uses full software tracing. Separate budgets may skip either mode. Measured auto compares completed GPU trace scopes for an unchanged certified scene, camera and viewport; unavailable/nested scopes retain software. Cold AS builds are excluded from trace measurements. This is not a native-only or whole-frame performance guarantee.</StudioAlert>
              {([['nativeValidationGeometryMiB','Native geometry (MiB)',1,1024],['nativeValidationScratchMiB','Native experiment scratch (MiB)',1,512],
                 ['nativeValidationBuildMegaWork','Native build (million units)',1,4096],['nativeValidationMegaWork','Native extra work (million units)',1,4096]] as const).map(([key,label,min,max]) =>
                <StudioField key={key} label={label} htmlFor={'hybrid-ao-'+key}>
                  <StudioInput key={String(ao[key])} id={'hybrid-ao-'+key} type="number" defaultValue={ao[key]}
                    min={min} max={max} step={1} disabled={busy}
                    onBlur={event => {
                      const value=event.target.valueAsNumber;
                      if(Number.isInteger(value)&&value>=min&&value<=max&&value!==ao[key]) updateAo({ [key]: value });
                    }} onKeyDown={event => { if(event.key==='Enter')event.currentTarget.blur(); }}/>
                </StudioField>)}
            </>}
          </>}
          <StudioField label="Planetary terrain" htmlFor="hybrid-ao-planetary">
            <StudioSelect id="hybrid-ao-planetary" value={ao.planetaryWorld ? 'on' : 'off'} disabled={busy}
              onChange={event => updateAo({ planetaryWorld: event.target.value === 'on' })}>
              <option value="off">Ordinary planet renderer</option>
              <option value="on">Complete exact cube-sphere</option>
            </StudioSelect>
          </StudioField>
          {ao.planetaryWorld && <StudioAlert>GameClient / hosted Play: bounded single dry surface body, all six finest faces, no fog, vegetation, atmosphere, cave cuts or incompatible opaque custom draws. Requires native exact HDR depth replay. Unready geometry uses ordinary rendering.</StudioAlert>}
          <StudioField label="Streamed receiver region" htmlFor="hybrid-ao-regional">
            <StudioSelect id="hybrid-ao-regional" value={ao.regionalWorld ? 'on' : 'off'} disabled={busy}
              onChange={event => updateAo({ regionalWorld: event.target.value === 'on' })}>
              <option value="off">Complete world only</option>
              <option value="on">Certified regional opaque AO</option>
            </StudioSelect>
          </StudioField>
          {ao.regionalWorld && <>
            <StudioAlert>GameClient WorldScene requires regionalAoBoundsCertified in its streamedWorld manifest, and resident cells across the entire ray-support halo. Outside the receiver window, original lighting is preserved.</StudioAlert>
            <StudioField label="Receiver half extent (m)" htmlFor="hybrid-ao-regionHalfExtent">
              <StudioInput key={String(ao.regionHalfExtent)} id="hybrid-ao-regionHalfExtent" type="number" defaultValue={ao.regionHalfExtent}
                min={1} max={4096} step={1} disabled={busy}
                onBlur={event => {
                  const value=event.target.valueAsNumber;
                  if(Number.isInteger(value)&&value>=1&&value<=4096&&value!==ao.regionHalfExtent) updateAo({ regionHalfExtent: value });
                }} onKeyDown={event => { if(event.key==='Enter')event.currentTarget.blur(); }}/>
            </StudioField>
            <StudioField label="Caverns receiver half height (m)" htmlFor="hybrid-ao-regionHalfHeight">
              <StudioInput key={String(ao.regionHalfHeight)} id="hybrid-ao-regionHalfHeight" type="number" defaultValue={ao.regionHalfHeight}
                min={1} max={4096} step={1} disabled={busy}
                onBlur={event => {
                  const value=event.target.valueAsNumber;
                  if(Number.isInteger(value)&&value>=1&&value<=4096&&value!==ao.regionHalfHeight) updateAo({ regionHalfHeight: value });
                }} onKeyDown={event => { if(event.key==='Enter')event.currentTarget.blur(); }}/>
            </StudioField>
          </>}
          <StudioField label="LENS secondary cameras" htmlFor="hybrid-ao-secondary">
            <StudioSelect id="hybrid-ao-secondary" value={ao.secondaryViews ? 'on' : 'off'} disabled={busy}
              onChange={event => updateAo({ secondaryViews: event.target.value === 'on' })}>
              <option value="off">Primary only</option>
              <option value="on">Certified prepared cameras</option>
            </StudioSelect>
          </StudioField>
          {ao.secondaryViews && <StudioField label="Maximum secondary AO owners" htmlFor="hybrid-ao-secondaryMaxViews">
            <StudioSelect id="hybrid-ao-secondaryMaxViews" value={String(ao.secondaryMaxViews)} disabled={busy}
              onChange={event => updateAo({ secondaryMaxViews: Number(event.target.value) })}>
              {[1,2,3,4].map(n => <option key={n} value={String(n)}>{n}</option>)}
            </StudioSelect>
          </StudioField>}
          <StudioField label="Temporal AO" htmlFor="hybrid-ao-temporal">
            <StudioSelect id="hybrid-ao-temporal" value={ao.temporal ? 'on' : 'off'} disabled={busy}
              onChange={event => updateAo({ temporal: event.target.value === 'on' })}>
              <option value="off">Off</option>
              <option value="on">Accumulate unchanged opaque geometry</option>
            </StudioSelect>
          </StudioField>
          {ao.temporal && <>
            <StudioField label="Reactive history" htmlFor="hybrid-ao-reactive">
              <StudioSelect id="hybrid-ao-reactive" value={ao.reactiveTemporal ? 'on' : 'off'} disabled={busy}
                onChange={event => updateAo({ reactiveTemporal: event.target.value === 'on' })}>
                <option value="off">Unchanged opaque scene only</option>
                <option value="on">Keep history outside moving occluders</option>
              </StudioSelect>
            </StudioField>
            {ao.reactiveTemporal && <StudioField label="Deformed occluders" htmlFor="hybrid-ao-deformed">
              <StudioSelect id="hybrid-ao-deformed" value={ao.deformedTemporal ? 'on' : 'off'} disabled={busy}
                onChange={event => updateAo({ deformedTemporal: event.target.value === 'on' })}>
                <option value="off">Rigid sources only</option>
                <option value="on">Use exact GPU pose bounds</option>
              </StudioSelect>
            </StudioField>}
            <StudioAlert>Reactive history resets around old and new rigid bounds and, when enabled, up to four spatial groups of actual GPU pose bounds. At most 128 posed primitives. Missing proof, unsupported geometry, camera jumps and exhausted budgets use raw AO or exact static history.</StudioAlert>
            {([['historyMiB','History memory (MiB)',1,512,1],['historyMegaWork','History work (million units)',1,4096,1],
               ['historyFrames','Maximum history frames',1,64,1],['historyWeight','History blend',0,.99,.01]] as const).map(([key,label,min,max,step]) =>
              <StudioField key={key} label={label} htmlFor={'hybrid-ao-'+key}>
                <StudioInput key={String(ao[key])} id={'hybrid-ao-'+key} type="number" defaultValue={ao[key]}
                  min={min} max={max} step={step} disabled={busy}
                  onBlur={event => {
                    const value=event.target.valueAsNumber;
                    if(Number.isFinite(value)&&value>=min&&value<=max&&value!==ao[key]) updateAo({ [key]: value });
                  }} onKeyDown={event => { if(event.key==='Enter')event.currentTarget.blur(); }}/>
              </StudioField>)}
          </>}
          {([['divisor','Resolution divisor',1,32,1],['samples','Rays per receiver',1,16,1],
            ['radius','Ray radius',.01,256,.25],['maxVisits','Max BVH visits',1,4096,1],
            ['traceMegaWork','Ray work (million units)',1,4096,1],
            ['geometryMiB','Geometry budget (MiB)',1,1024,1],['strength','AO strength',0,1,.05]] as const).map(([key,label,min,max,step]) =>
              <StudioField key={key} label={label} htmlFor={'hybrid-ao-'+key}>
                <StudioInput key={String(ao[key])} id={'hybrid-ao-'+key} type="number" defaultValue={ao[key]}
                  min={min} max={max} step={step} disabled={busy}
                  onBlur={event => {
                    const value=event.target.valueAsNumber;
                    if(Number.isFinite(value)&&value!==ao[key]) updateAo({ [key]: value });
                  }} onKeyDown={event => { if(event.key==='Enter')event.currentTarget.blur(); }}/>
              </StudioField>)}
        </>}
      </StudioSection>}
      <StudioAlert>{status}</StudioAlert>
    </>}
  </StudioSection>;
}
