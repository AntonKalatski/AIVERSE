# Wizard agent lines are cut at whole UTF-8 characters

Base: main at 9803bfd4c3. Branch `fix/wizard-agent-utf8-clip`, code commit 88f2a911cb.

## Problem

`clip()` in `apps/editor/core/WizardAgent.cpp` shortens what the wizard / Studio agent prints (assistant text 300 bytes, tool input 120, errors 400) with `s.substr(0, n)`. Agent text is often Cyrillic (two bytes a letter), so the cut regularly lands inside a character and the line shows a broken character before the ellipsis. Same class of bug as #436 (wizard idea cut).

## Change

`clip()` uses `wiz::utf8Prefix(s, n)` (from `GameWizardImpl.h`, already included), the helper #436 added and tested.

## Verification

- Fork verify run, Linux gcc, target `aiverse_tests`, ctest `^aiverse_tests$`: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48962594590 — `WizardAgent.cpp` compiled into `aiverse_editor_core` with `-Werror`; `aiverse_tests` Passed (1/1, 78.8 s).

## Not run

Windows, macOS, a live agent run in Studio; Mac quick gate.

## Next step

Review, then squash into main.
