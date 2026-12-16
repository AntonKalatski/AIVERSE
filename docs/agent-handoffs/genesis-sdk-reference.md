# GENESIS SDK reference correction

CI run 49677887728 on 0eabb63f67, Linux ARM64 job 153019134856:
skill_audit was the only failure in 1000 tests. Reproduced on main
87dc304cd1 after syncing the original claude/genesis-intent branch at
52c2a6cfa06ca6f62837c2754249e90b8edf39b8. Its tree matched main.

The game template clones the GENESIS SDK inside the game's plugin
directory. Its sources belong to that external repository. Commit
c8bea7ab0be1a663d89c98cc36cf097a68b5ba08 links the game template,
source directory, Kit.h and pinned engine instructions explicitly in
skills/world/aiverse-genesis-world/SKILL.md. Verified those SDK paths
against GitHub. No parser exceptions or changes to runtime code.

docs/evidence/genesis-sdk-reference.json and the corresponding log
cover the strict skill audit, parser tests, 339 skills and 26 intents,
and catalog regressions. Next verify the combined branch in CI.
