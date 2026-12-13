# Wizard reason for an idea with no template word

`game_make_plan` (planGame) told the Operator "идея не задана: мастер выбрал сам" even when an idea was given but none of
its words matched a template keyword. The template choice stays the same (a well-rounded template picked by the seed);
only the reason differs now: a non-blank idea gets "в идее нет слов ни одного шаблона: мастер выбрал сам", an empty or
blank idea keeps the old text.

Implementation paths: apps/editor/core/GameWizard.cpp, tests/tests_editor.cpp.

Tests: `game_wizard_plan_picks_a_template_by_the_idea` now checks that an idea with no template word still yields a safe
template with the new reason, and that a blank idea keeps the old reason.

Verification at e4fba48221e1e25776ca4166df8c612d05b9c15b: Linux x64 gcc (fork CI, target `aiverse_tests`, ctest
`^aiverse_tests$`) built `aiverse_editor_core` (so `AIVERSE_TESTS_EDITOR_CORE` is on) and `tests/tests_editor.cpp`;
ctest reported `aiverse_tests .... Passed` and `100% tests passed, 0 tests failed out of 1`. CTest hides the per-case
`[ OK ]` lines of a passing run, so the case line itself is not in the log. Windows, macOS, web and Android were not run
(platform-neutral string logic); the merged-tree Mac quick gate is still due before main.

Risks: the idea checked is the combined text planGame builds from the idea and the art folder notes, so notes in the art
folder alone also count as a given idea. No other code, doc, skill or Studio text quotes the old reason string.
