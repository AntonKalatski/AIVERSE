# Stage 44.5f10e3g — Audited gameplay colour overlays

Base a8588460e0036ab53961223668eae0e8d45faf86.
GameOverlays uses a private friend-only Renderer3D queue for its existing blended no-depth-write custom callback. Count it separately in the strict VSM custom callback inventory and clear the count on all existing reset paths. Ordinary primary GameView permits gameplay overlays; paint layers and unqualified custom passes still refuse.

Native compile, CTest, GPU parity, timing and skill catalog NOT RUN. Main unchanged. Combined batch with e3f/e3g/e3h.
