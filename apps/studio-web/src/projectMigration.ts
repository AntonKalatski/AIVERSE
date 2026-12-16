import type { ProjectMigrationReport, ProjectMigrationScope } from './types';

// Never echo paths or edits from the report back as write instructions.
export function migrationRequest(scope: ProjectMigrationScope, preview: ProjectMigrationReport | null,
  confirmed: boolean, blocked: boolean) {
  if (!scope.expectedProject || !scope.expectedLifetime || !confirmed || blocked || !preview?.ticket ||
      !preview.dryRun || preview.applied || preview.errors.length || preview.fromFormat >= preview.toFormat) return null;
  return {expectedProject: scope.expectedProject, expectedLifetime: scope.expectedLifetime,
    ticket: preview.ticket, confirmed: true as const};
}
