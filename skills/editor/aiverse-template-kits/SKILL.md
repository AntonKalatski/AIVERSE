---
name: aiverse-template-kits
description: Studio template kits - the genre a user picks when creating a project maps to existing capability packages and acceptance scenarios; Studio is the only place where a genre name exists.
---

# Template kits (Studio data)

The engine has no genres. A genre exists only in Studio, as a project template chosen at project creation. Template
kits are Studio data in `apps/studio-native/template-kits.json`: for each kit an `id`, a display `family`, the
capability `packages` (ids from `libraries/catalog.json`) a template of that kind uses, the `acceptance` scenarios
to implement and verify, and the `integration` work the project still owns. `aliases` map short ids (`rts`, `rpg`).

1. Read the kit for the template being created and select those packages with `aiverse-orchestrator`. Configure
   engine rules and the template's data before writing code.
2. Kits are composition recipes, not generated games. Implement the named acceptance scenarios in the project and
   verify them with real tests and captures.
3. Never read a kit, its `family` or the template genre from engine, library, simulation or runtime code; nothing
   outside the Studio project-creation flow may branch on it.
4. When adding or changing a kit, run `python3 apps/studio-native/tests/template_kits_check.py` (CTest
   `studio_template_kits`): ids are unique, every package exists in the catalog, lists are non-empty.
