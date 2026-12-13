/** Pure helpers of the Build panel's "MARKUP in Release" card (tested without React). docs/markup.md */

export const MARKUP_RELEASE_RISKS = [
  'MARKUP, LivePatch and the Agent Bridge client are compiled into the Release build. Anyone who runs it can pause the game, ' +
    'change objects, rules and logic on the fly (LivePatch) and talk to the bridge computer.',
  'The build trusts your local bridge certificate (Android: the release APK too) and keeps the code that applies live edits. ' +
    'Never publish it in a store or hand it to players.',
  'It cannot be combined with protection: the protected build hides and locks the content, MARKUP opens it for editing.',
];

export const MARKUP_RELEASE_USE =
  'For testers: they mark a problem on the real Release build, write a note and press Send to Agent, ' +
  'as in a Debug build. Build with the Agent Bridge running (tools/agent_bridge/run_bridge.py start) to send to the agent.';

/** Warnings for the selected configuration. */
export function markupReleaseNotes(release: boolean, protectionOn: boolean, config: string): string[] {
  const notes: string[] = [];
  if (release && protectionOn) notes.push('Protection is on: the Release build will stop. Turn protection off or turn MARKUP in Release off.');
  if (release && config === 'Debug') notes.push('Debug builds always have MARKUP; this setting changes Release builds.');
  return notes;
}

/** Turning it on is refused while protection is on (same rule as the build tool and Studio). */
export function canEnableMarkupRelease(protectionOn: boolean): boolean { return !protectionOn; }
