# Project format migration

Stage def13e016fa7c73f651283cb1f22d864fc4d0daa. The main Studio shell prompts
after loading a legacy project copy. File → Migrate Project… reopens the dialog.
StudioDialog owns dismissal and focus. StudioCheckbox and StudioButton handle the
ordinary widgets. No custom device or keyboard bindings.

The snapshot carries project.migrationLifetime only for eligible workspaces.
studio.projectMigration takes expectedProject and expectedLifetime, returns
the common migration report and a single-use ticket on a clean plan.
studio.projectMigrationApply requires the same scope, ticket and confirmed=true.
The renderer never supplies edits. StudioHost handles Play and reopens using
the same background switch as the hub. StudioSession rejects unsaved changes,
builds, hosted agents and collaboration. Reread before publishing, compare the
plan fingerprint and let the existing journal check preimages at commit.

Tests and outstanding capture work are in
docs/agent-handoffs/project-migrate-5-studio.md. No added dock panel.
