/** Browser demo of the Build panel's Cloud build card (the native Studio runs tools/cloudbuild/cloud_build.py).
 * The status and runs below are recorded answers of cloud_build_status / cloud_build_runs (docs/cloud-build.md). */
import type { StudioParams, StudioResult } from './types';
import recorded from './mockCloudBuild.json' with {type:'json'};

export function mockCloudBuildOp({ op }: StudioParams['studio.op']): StudioResult['studio.op'] {
  const data = recorded as Record<string, unknown>;
  if (op === 'cloud_build_check' || op === 'cloud_build_runs' || op === 'cloud_build_status' || op === 'cloud_build_secrets')
    return { op, result: data[op], changed: false };
  throw new Error('Open the native Studio to change the repository or start a cloud build');
}

/** Minimal Build panel answers for the browser demo, so the Publish workspace opens without the native Studio. */
export function mockBuildPanel(method: string, projectPath: string): unknown {
  if (method === 'studio.buildInfo') return {
    project: projectPath, targets: [{id: 'web', name: 'Web', built: false}, {id: 'android', name: 'Android', built: false}, {id: 'ios', name: 'iOS', built: false}],
    toolFound: true, outDir: 'Builds', running: false, label: '', exitCode: 0, runs: 0, dirty: false,
    identity: {name: 'Iron and Gold', id: 'com.example.ironandgold', version: '1.0.0', build: 1, orientation: 'landscape'},
    protection: null, protectionRevision: 'demo', markup: null, markupRevision: 'demo', gameWindow: null, windowRevision: 'demo',
  };
  if (method === 'studio.buildLog') return {run: 0, from: 0, next: 0, text: '', size: 0, running: false, label: '', exitCode: 0, cancelled: false, runs: 0, logFile: ''};
  if (method === 'studio.buildToolchain') return {target: 'web', host: 'browser', hostSupported: false, hostNote: 'Local builds need the native Studio', ok: false, missing: [], requirements: []};
  if (method === 'studio.buildEstimate') throw new Error('Open the native Studio to estimate the build size');
  return undefined;
}
