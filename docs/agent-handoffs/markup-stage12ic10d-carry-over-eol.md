# MARKUP Stage 12I-C10D — carry-over Git checkout representation

Base 5d0bafd1a356fb0c4e02e69bf731d7c018968770; branch feature/markup-completion; draft PR #342.

Operator reported bridge-enabled Debug compilation, Workspace MCP 2/2 and Agent Bridge stdio PASS at prior runner; Python tests failed. 02ad81fb: 37 tests, one failure and one error. 5d0bafd1: 38 tests, one failure and three errors; Git warned LF will be replaced by CRLF. Reproduced actual Git apply --index on temporary synthetic repos with core.autocrlf true, false and input: true materializes CRLF while index is exact LF.

Prior project-relative path fix retained. Validate exact SHA-256/size of Git index blob; working bytes must be identical or the exact full LF-to-CRLF conversion of a CR-free non-binary blob. Git diff must also confirm working representation consistent with the index. No whitespace normalization of manifest or index; no hash bypass or global config changes. Tests now exercise nested/root repositories with explicit autocrlf modes, explicit eol=crlf attribute and mismatched/tampered content. Existing branch/dirty index/extra path checks preserved.

Files: tools/agent_bridge/carry_over.py, tests/agent_bridge/test_native_module.py, docs/features/aiverse-markup.json. Isolated Git behavior reproduced; full revised Python suite NOT RUN here. Re-run existing suite with python -B -m unittest discover -s tests/agent_bridge -p 'test_*.py'. Native C++ source unchanged in this follow-up. Main unchanged.
