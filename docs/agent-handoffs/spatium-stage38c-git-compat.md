# SPATIUM Stage 38C — Git compatibility

Owner log at `00826079a2e1` stops before configure: `git merge-tree --write-tree` exits 128 with `fatal: unknown rev --write-tree`. The installed Git does not accept the modern option. No CPU or GPU acceptance result for that HEAD.

Commit `38bf39e43a774a1dbb9b5543821d3ba256c5c543` changes `tools/spatial/native_acceptance.py`: when either requested revision is an ancestor of the other, prove ancestry with `git merge-base --is-ancestor` and record the probe method. A divergent history still requires modern `merge-tree --write-tree`; no legacy conflict-check approximation is accepted. No runtime API or catalog changes.

Native rerun and old-Git execution not performed through the connector. Retry the full Metal acceptance at the new exact clean integration HEAD, preserving `--main-ref origin/main`. The merged-tree quick gate and other platform evidence remain outstanding.
