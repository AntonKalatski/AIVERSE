# studio-collab — C9 handoff (devlog, roadmap done, site)

Branch: claude/project-thread-67xo7i.

What: devlog entry docs/devlog/entries/2026-12-13-studio-collab.json with three real frames
(docs/devlog/media/2026-12-13-studio-collab/: two Studios on a Mac and the guest's presence, captured by the
Mac thread on main d43e1377 with Metal; the HTML5 Studio in Chromium joined to a native host, captured on Linux),
roadmap studio/studio-collab -> done (2026-12-13), docs/devlog/live regenerated with tools/site/build.py feed.

Evidence of the live check (relayed by the coordinator, Mac, main d43e1377): host started a session, guest joined
by invite; presence (selection box in the host's colour, Hierarchy dot, "1 object selected"); Unit.Owner host ->
guest and map name guest -> host; both windows converged. Mac CTest: collab_tests, collab_link_tests,
collab_relay_tests, collab_studio_tests, collab_web_interop PASS.
Not checked live: relay over the internet, crash recovery, per-author undo, a browser on an HTTPS page via TLS proxy.

`python3 tools/site/build.py check`: 234 entries, 0 errors.
