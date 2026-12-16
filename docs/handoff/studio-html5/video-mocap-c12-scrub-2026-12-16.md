# C12 sampled timeline in Studio, 2026-12-16

Branch `claude/project-thread-3361bp`, implementation
`a8a15d26b1cee14ba5d36fae02a176c2597a8fe6`.
The [stage handoff](../../agent-handoffs/video-mocap-c12-scrub.md)
lists paths, exact test evidence and acceptance scope.

With the trimmed test MOV loaded in Video mocap, the Sequence time range
has min 0, step 1 and max 2. Focus the slider and step through all three
poses in both directions. The ruler, caption and accessible text should
agree. The end should show 0.13 s, frame 3/3 and the 0.233333 s source
picture. A lane click chooses the closest visible sample. Reopen Motion
Director and verify its ruler still takes seconds and its keys still nudge.

| Subsystem | Status | Remaining work |
|---|---|---|
| Web timeline | implemented in source | Repeat in the native WebView after the frontend rebuild. |
| Overlay and Inspector | partial | Verify selected pictures in both directions on the file fixture. |
| Live devices | not tested | Excluded from this check. |
