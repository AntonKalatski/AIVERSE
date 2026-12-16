"""Offline Studio plugin manager: whole catalog, HTML panels, native packages, dependencies, rollback."""
import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/studio-plugins"))
sys.dont_write_bytecode = True
import manager as m
from manager import pkg


def sha(data):
    return hashlib.sha256(data).hexdigest()


def fails(*args, text=""):
    try:
        m.manage(*args)
    except (OSError, ValueError, pkg.PkgError) as error:
        assert text in str(error), error
        return
    raise AssertionError(str(args) + " should fail")


with tempfile.TemporaryDirectory() as tmp:
    base = Path(tmp)
    home = base / "plugins"
    index_file = base / "index.json"
    os.environ.update(AIVERSE_STUDIO_PLUGIN_HOME=str(home), AIVERSE_STUDIO_PLUGIN_CATALOG=str(index_file),
                      AIVERSE_PACKAGES_OFFLINE="1")
    # Unsigned test builds: the first part runs with a keyless trust file (the shipped one lists the author's key).
    keyless = base / "keyless-trust.json"
    keyless.write_text(json.dumps({"schema": 3, "authors": [{"github": "chromealex", "name": "AIVERSE", "keys": []}]}),
                       encoding="utf-8")
    os.environ["AIVERSE_STUDIO_TRUST_FILE"] = str(keyless)
    entries = {}

    def write_index():
        index_file.write_text(json.dumps({"schema": 2, "plugins": list(entries.values())}), encoding="utf-8")

    def publish_panel(pid, version, html=b"<p>panel</p>", inner=None, extra=None):
        archive = base / f"{pid}-{version}.zip"
        info = dict(id=pid, title=pid.title(), version=inner or version, abi="aiverse-panel-1", sha256=sha(html))
        with zipfile.ZipFile(archive, "w") as z:
            z.writestr(pid + "/panel.json", json.dumps(info))
            z.writestr(pid + "/panel.html", html)
            for name, data in (extra or {}).items():
                z.writestr(name, data)
        entries[pid] = dict(id=pid, title=pid.title(), summary={"en": "Panel " + pid, "ru": "Панель"}, requires=[],
                            builds=[dict(target="aiverse-panel-1", version=version, archive=archive.name,
                                         size=archive.stat().st_size, sha256=pkg.sha256_file(archive))])
        write_index()

    def publish_native(pid, version, requires=(), abi="aiverse-studio-1"):
        archive = base / f"{pid}-{version}.zip"
        files = {"plugin.module": (pid + version).encode(), "panel.js": b"export function mount(){}", "panel.css": b""}
        files["panel.css"] = b"/* css */"
        info = dict(id=pid, version=version, abi=abi, requires=[{"id": r} for r in requires],
                    files={k: sha(v) for k, v in files.items()})
        with zipfile.ZipFile(archive, "w") as z:
            for name, data in files.items():
                z.writestr(pid + "/" + name, data)
            z.writestr(pid + "/plugin.json", json.dumps(info))
            z.writestr("package.py", "print('not extracted')")
        entries[pid] = dict(id=pid, title=pid.title(), requires=list(requires),
                            builds=[dict(target=m.TARGET, version=version, archive=archive.name,
                                         size=archive.stat().st_size, sha256=pkg.sha256_file(archive))])
        write_index()

    # Every catalog plugin is listed, including ones without a build for this machine.
    publish_panel("vision", "0.7.38", extra={"README.txt": b"ignored"})
    publish_native("medical", "1.5.3", abi="aiverse-medical-1")
    publish_native("hospital", "0.1.0", requires=["medical"])
    entries["windows-only"] = dict(id="windows-only", title="Windows only", requires=[],
                                   builds=[dict(target="windows-x86_64", version="1.0.0", archive="w.zip", size=1, sha256="0" * 64)])
    write_index()
    state = m.manage("status")
    assert [p["id"] for p in state["plugins"]] == ["vision", "medical", "hospital", "windows-only"], state
    assert not home.exists(), "status must not write"
    by = {p["id"]: p for p in state["plugins"]}
    assert by["vision"]["kind"] == "panel" and by["hospital"]["kind"] == "native" and not by["windows-only"]["available"]
    assert by["vision"]["summary"]["ru"] == "Панель"

    # Plugin page data: description and media pass through, only https URLs survive.
    entries["vision"].update(description={"en": "Long text", "ru": "Длинный текст"}, license="MIT", status="preview",
                             logo="https://example.org/logo.svg", **{"logo-dark": "http://example.org/dark.svg"},
                             media=[{"type": "image", "url": "https://example.org/a.png", "caption": {"en": "A"}},
                                    {"type": "video", "url": "https://example.org/b.mp4", "poster": "javascript:alert(1)"},
                                    {"type": "image", "url": "file:///etc/passwd"},
                                    {"type": "image", "url": "https://user:pw@example.org/c.png"},
                                    {"type": "script", "url": "https://example.org/x.js"}])
    write_index()
    vision = {p["id"]: p for p in m.manage("status")["plugins"]}["vision"]
    assert vision["description"]["ru"] == "Длинный текст" and vision["license"] == "MIT" and vision["status"] == "preview"
    assert vision["logo"] == "https://example.org/logo.svg" and vision["logoDark"] == ""
    assert [(x["type"], x["url"], x["poster"]) for x in vision["media"]] == [
        ("image", "https://example.org/a.png", ""), ("video", "https://example.org/b.mp4", "")], vision["media"]

    # Verified author: the repository's GitHub owner, listed in verified-authors.json, with a build from that account.
    authors = m.verified_authors()
    assert authors.get("chromealex") == "AIVERSE", authors
    gh = lambda u: "https://github.com/" + u
    entry = dict(repository=gh("chromealex/x"), build=dict(url=gh("chromealex/x/releases/download/v1/x.zip")))
    url = lambda b: b["url"]
    assert m.author_of(entry, url, authors) == ("chromealex", True)
    assert m.author_of(dict(entry, build=dict(url=gh("someone/x/releases/download/v1/x.zip"))), url, authors) == ("chromealex", False)
    assert m.author_of(dict(entry, build=dict(url="https://raw.githubusercontent.com/chromealex/AIVERSE-PACKAGES/main/x.zip")), url, authors) == ("chromealex", True)
    assert m.author_of(dict(entry, build=dict(url="/local/x.zip")), url, authors) == ("chromealex", False)
    assert m.author_of(dict(entry, build=None), url, authors) == ("chromealex", True)
    assert m.author_of(dict(repository=gh("someone/x"), build=None, verified=True, author="chromealex"), url, authors) == ("someone", False)
    assert m.author_of(dict(repository="https://example.org/chromealex/x", build=None), url, authors) == ("", False)
    assert m.github_owner("https://user:pw@github.com/chromealex/x") == ""
    by = {p["id"]: p for p in m.manage("status")["plugins"]}
    assert all(p["verified"] is False for p in by.values()), by  # local catalog: archives are local files

    # Logos saved by a refresh come back as data URLs; anything else stays the https URL.
    svg = "https://example.org/logo.svg"
    assert m.cached_logo(home, svg) == svg and m.cached_logo(home, "http://x/a.svg") == ""
    m.logo_file(home, svg).parent.mkdir(parents=True, exist_ok=True)
    m.logo_file(home, svg).write_bytes(b"<svg xmlns='http://www.w3.org/2000/svg'/>")
    assert m.cached_logo(home, svg).startswith("data:image/svg+xml;base64,")
    m.logo_file(home, svg).write_bytes(b"<html>not a logo</html>")
    assert m.cached_logo(home, svg) == svg
    assert m.logo_file(home, "https://example.org/logo.gif") is None
    m.logo_file(home, svg).unlink()

    # Download progress is reported while installing and cleared afterwards.
    reports = []
    original = m.Progress.report
    m.Progress.report = lambda self, pid, phase, got=0, total=0, force=False: (reports.append((pid, phase, got, total)),
                                                                           original(self, pid, phase, got, total, force))
    by = {p["id"]: p for p in m.manage("install", "vision")["plugins"]}
    m.Progress.report = original
    size = entries["vision"]["builds"][0]["size"]
    assert reports[0] == ("vision", "connect", 0, size) and reports[1] == ("vision", "download", 0, size), reports
    assert ("vision", "download", size, size) in reports and reports[-1] == ("vision", "install", size, size), reports
    assert not (home / ".downloads" / "progress.json").exists()

    # A slow link: the response arrives in small pieces over seconds and every 0.1 s gets a report.
    class Slow:
        def __init__(self, data): self.data, self.at = data, 0
        def read1(self, n):
            clock[0] += 0.05
            piece = self.data[self.at:self.at + min(n, 20000)]
            self.at += len(piece)
            return piece
        def __enter__(self): return self
        def __exit__(self, *a): pass
    payload = os.urandom(300000)
    clock = [1000.0]
    saved = (m.urllib.request.urlopen, m.time.time, m.pkg.offline)
    m.urllib.request.urlopen, m.time.time, m.pkg.offline = (lambda *a, **k: Slow(payload)), (lambda: clock[0]), (lambda: False)
    try:
        slow, seen = m.Progress(home), []
        slow.report("x", "connect", 0, len(payload), force=True)
        m.fetch("https://example.org/x.zip", home / "slow.zip", hashlib.sha256(payload).hexdigest(), len(payload),
                lambda got, total: (slow.report("x", "download", got, total),
                                    seen.append(json.loads((home / ".downloads" / "progress.json").read_text(encoding="utf-8"))["received"])))
    finally:
        m.urllib.request.urlopen, m.time.time, m.pkg.offline = saved
        slow.clear()
        (home / "slow.zip").unlink(missing_ok=True)
    steps = sorted(set(seen))
    assert len(steps) >= 6 and steps[0] == 0 and steps == sorted(steps), steps

    # HTML panel: only the listed files are extracted.
    assert by["vision"]["installed"] == "0.7.38" and by["vision"]["requiredBy"] == []
    assert sorted(f.name for f in (home / "vision").iterdir()) == ["panel.html", "panel.json"]
    fails("install", "vision", text="Already installed")
    fails("install", "windows-only", text="no build")
    fails("install", "../evil", text="Invalid plugin id")
    fails("install", "missing", text="Unknown plugin")
    fails("bogus", text="Unknown plugin action")

    # A native package installs its requirement first.
    by = {p["id"]: p for p in m.manage("install", "hospital")["plugins"]}
    assert by["hospital"]["installed"] == "0.1.0" and by["medical"]["installed"] == "1.5.3"
    assert os.access(home / "hospital" / "plugin.module", os.X_OK)
    assert not (home / "hospital" / "package.py").exists()
    fails("remove", "medical", text="Remove Hospital first")
    assert {p["id"]: p for p in m.manage("status")["plugins"]}["medical"]["requiredBy"] == ["hospital"]

    # Update: wrong inner version and damaged archives leave the installed version in place.
    fails("update", "vision", text="No newer")
    publish_panel("vision", "0.8.0", html=b"<p>new</p>", inner="0.7.38")
    fails("update", "vision", text="versions differ")
    publish_panel("vision", "0.8.0", html=b"<p>new</p>")
    (base / "vision-0.8.0.zip").write_bytes(b"damaged")
    fails("update", "vision")
    assert json.loads((home / "vision/panel.json").read_text(encoding="utf-8"))["version"] == "0.7.38"
    publish_panel("vision", "0.8.0", html=b"<p>new</p>")
    assert {p["id"]: p for p in m.manage("refresh")["plugins"]}["vision"]["update"]
    assert {p["id"]: p for p in m.manage("update", "vision")["plugins"]}["vision"]["installed"] == "0.8.0"
    assert (home / "vision/panel.html").read_bytes() == b"<p>new</p>"

    # A tampered panel fails verification and blocks nothing else.
    (home / "vision/panel.html").write_bytes(b"<script>tampered</script>")
    try:
        m.verify(home / "vision")
        raise AssertionError("tampered panel accepted")
    except ValueError as error:
        assert "Checksum" in str(error)

    # Interrupted update: the backup is restored when the new folder is missing.
    (home / "vision").rename(home / "vision.previous")
    (home / "vision.previous/panel.html").write_bytes(b"<p>new</p>")
    assert m.manage("status")["warning"].startswith("Interrupted")
    m.manage("refresh")
    assert (home / "vision/panel.html").read_bytes() == b"<p>new</p>" and not (home / "vision.previous").exists()

    # Foreign files block removal; removal deletes only the package's own files.
    (home / "vision/notes.txt").write_text("mine", encoding="utf-8")
    fails("remove", "vision", text="Unrecognized")
    (home / "vision/notes.txt").unlink()
    m.manage("remove", "hospital")
    m.manage("remove", "medical")
    m.manage("remove", "vision")
    assert m.read_state(home) == {"schema": 1, "disabled": [], "permissions": {}, "devMode": False, "local": {}}, m.read_state(home)
    assert not any(p.name in ("vision", "medical", "hospital") for p in home.iterdir())
    assert all(not p["installed"] for p in m.manage("status")["plugins"])
    fails("remove", "vision", text="Not installed")

    # aiverse-studio-plugin-1: portable UI plugin and a trusted native plugin that requires it.
    def publish_plugin(pid, version, trust="sandboxed", native=False, requires=None, permissions=("project.read",), target=None):
        archive = base / f"{pid}-{version}.zip"
        files = {"main.js": b"export function activate(){return []}", "main.css": b"/* css */"}
        entry = {"ui": "main.js", "style": "main.css"}
        if native:
            files["plugin.dylib"] = (pid + version).encode()
            entry["native"] = {m.TARGET: "plugin.dylib"}
        info = dict(id=pid, version=version, abi="aiverse-studio-plugin-1", studio=">=4.0.0 <5.0.0", trust=trust,
                    permissions=list(permissions), requires=requires or {}, entry=entry,
                    contributes={"windows": [{"id": "main", "title": pid.title()}]},
                    files={k: sha(v) for k, v in files.items()})
        with zipfile.ZipFile(archive, "w") as z:
            for name, data in files.items():
                z.writestr(pid + "/" + name, data)
            z.writestr(pid + "/plugin.json", json.dumps(info))
        entries[pid] = dict(id=pid, title=pid.title(), requires=list(requires or {}), permissions=list(permissions),
                            builds=[dict(target=target or ("aiverse-studio-plugin-1" if not native else m.TARGET),
                                         version=version, archive=archive.name, size=archive.stat().st_size,
                                         sha256=pkg.sha256_file(archive))])
        write_index()

    publish_plugin("outline", "1.0.0")
    publish_plugin("outline-pro", "1.0.0", trust="trusted", native=True, requires={"outline": ">=1.0.0"},
                   permissions=("project.read", "ops:outline_*"))
    by = {p["id"]: p for p in m.manage("status")["plugins"]}
    assert by["outline"]["kind"] == "plugin" and by["outline-pro"]["permissions"] == ["project.read", "ops:outline_*"]
    by = {p["id"]: p for p in m.manage("install", "outline-pro")["plugins"]}
    assert by["outline"]["installed"] == "1.0.0" and by["outline-pro"]["kind"] == "plugin"
    assert by["outline-pro"]["trust"] == "trusted" and by["outline"]["trust"] == "sandboxed"
    assert by["outline"]["enabled"] and by["outline-pro"]["enabled"]
    assert sorted(f.name for f in (home / "outline-pro").iterdir()) == ["main.css", "main.js", "plugin.dylib", "plugin.json"]
    if os.name != "nt":  # Windows has no executable bit: os.access(X_OK) is true for every existing file
        assert os.access(home / "outline-pro" / "plugin.dylib", os.X_OK) and not os.access(home / "outline-pro" / "main.js", os.X_OK)
    saved = json.loads((home / "state.json").read_text(encoding="utf-8"))
    assert saved["permissions"]["outline-pro"] == ["project.read", "ops:outline_*"], saved

    # Enable / disable keeps files and respects requirements in both directions.
    fails("disable", "outline", text="Disable Outline-Pro first")
    assert not {p["id"]: p for p in m.manage("disable", "outline-pro")["plugins"]}["outline-pro"]["enabled"]
    assert (home / "outline-pro" / "plugin.dylib").exists()
    m.manage("disable", "outline")
    fails("enable", "outline-pro", text="Enable Outline first")
    m.manage("enable", "outline")
    by = {p["id"]: p for p in m.manage("enable", "outline-pro")["plugins"]}
    assert by["outline"]["enabled"] and by["outline-pro"]["enabled"]
    fails("enable", "vision", text="Not installed")
    # A catalog refresh never takes the folder lock for its download: enable/disable stay instant while it runs,
    # and a refresh during an install (lock held) still answers instead of failing as busy.
    with m.exclusive(home):
        assert "outline" in {p["id"] for p in m.manage("refresh")["plugins"]}
    fails("disable", "../x", text="Invalid plugin id")
    m.manage("disable", "outline-pro")
    m.manage("remove", "outline-pro")
    saved = json.loads((home / "state.json").read_text(encoding="utf-8"))
    assert "outline-pro" not in saved["disabled"] and "outline-pro" not in saved["permissions"], saved
    m.manage("remove", "outline")

    # A sandboxed plugin cannot ship native code; entries must be listed files.
    publish_plugin("bad-native", "1.0.0", trust="sandboxed", native=True)
    fails("install", "bad-native", text="trust: trusted")
    for bad in ({"trust": "root"}, {"permissions": ["../x"]}, {"permissions": ["fs.write"]}, {"permissions": ["ops:*"]}, {"entry": {"ui": "other.js"}}, {"studio": "latest"},
                {"contributes": {"ops": [{"name": "studio_save", "description": "not mine"}]}},
                {"contributes": {"ops": [{"name": "x_run"}]}}, {"contributes": {"ops": [{"name": "x_run", "description": "a"}] * 2}},
                {"contributes": {"ops": "x_run"}}, {"minApiVersion": 5}, {"minApiVersion": None},
                {"minApiVersion": "5.0.0"}, {"minApiVersion": "05.0"}, {"minApiVersion": ">=5.0"},
                {"minApiVersion": "5.-1"}, {"minApiVersion": "5.0 "}, {"minApiVersion": "5"}):
        info = dict(id="x", version="1.0.0", abi="aiverse-studio-plugin-1", trust="sandboxed", permissions=[],
                    entry={"ui": "main.js"}, files={"main.js": "0" * 64})
        info.update(bad)
        try:
            m.plugin_files(info)
            raise AssertionError("accepted " + json.dumps(bad))
        except ValueError:
            pass
    assert not (home / "bad-native").exists()
    good = dict(id="x", version="1.0.0", abi="aiverse-studio-plugin-1", trust="sandboxed", permissions=[],
                entry={"ui": "main.js"}, files={"main.js": "0" * 64},
                contributes={"ops": [{"name": "x_run", "description": "Run", "schema": {"type": "object"}}]})
    assert m.plugin_files(good) == {"main.js": "0" * 64}
    assert m.plugin_files(dict(good, minApiVersion="5.0")) == m.plugin_files(good)

    # Signatures (P6): author keys decide verified and, once listed, gate full-access installs.
    import sign as signer
    from manager import signing
    author_seed, other_seed = os.urandom(32), os.urandom(32)
    pub = lambda seed: signing.b64(signing.public_key(seed))
    trust_file = base / "trust.json"
    def write_trust(author_keys=()):
        trust_file.write_text(json.dumps({"schema": 3,
                                          "authors": [{"github": "chromealex", "name": "AIVERSE", "keys": list(author_keys)}]}), encoding="utf-8")
    os.environ["AIVERSE_STUDIO_TRUST_FILE"] = str(trust_file)
    write_trust()
    publish_plugin("signed-pro", "1.0.0", trust="trusted")
    entries["signed-pro"]["repository"] = "https://github.com/chromealex/signed-pro"
    write_index()
    by = lambda: {p["id"]: p for p in m.manage("status")["plugins"]}
    state = m.manage("status")
    assert state["signing"] is False and not state["warning"] and by()["signed-pro"]["signed"] is False, state
    assert {p["id"]: p for p in m.manage("install", "signed-pro")["plugins"]}["signed-pro"]["installed"] == "1.0.0"
    m.manage("remove", "signed-pro")  # no keys yet: nothing enforced (transition)
    write_trust(author_keys=[pub(author_seed)])
    assert m.manage("status")["signing"] is True
    assert by()["signed-pro"]["verified"] is False
    fails("install", "signed-pro", text="not signed by a verified author")
    m.manage("install", "outline")  # sandboxed plugins install without a signature
    m.manage("remove", "outline")
    # Publisher flow: signatures live next to each plugin in the catalog folder; the index generation applies them.
    folder = base / "catalog-repo"
    assert signer.sign_builds(index_file, "chromealex", other_seed, into=folder) == 1
    assert signer.apply_signatures(index_file, folder) == 1
    assert by()["signed-pro"]["verified"] is False  # signed by a key Studio does not list
    fails("install", "signed-pro", text="not signed by a verified author")
    assert signer.sign_builds(index_file, "someone-else", author_seed, into=folder) == 0
    assert signer.sign_builds(index_file, "chromealex", author_seed, into=folder) == 1
    saved = json.loads((folder / "signed-pro" / "signatures.json").read_text(encoding="utf-8"))
    assert len(saved["builds"]) == 1 and saved["builds"][0]["version"] == "1.0.0", saved  # replaced, not appended
    write_index()  # the catalog regenerates its index: signatures are gone until applied again
    assert by()["signed-pro"]["signed"] is False
    assert signer.apply_signatures(index_file, folder) == 1
    assert by()["signed-pro"]["verified"] is True and by()["signed-pro"]["signed"] is True
    assert {p["id"]: p for p in m.manage("install", "signed-pro")["plugins"]}["signed-pro"]["installed"] == "1.0.0"
    m.manage("remove", "signed-pro")
    # A new archive of the same version keeps no signature: apply skips it, and a copied one does not verify.
    stale = json.loads(index_file.read_text(encoding="utf-8"))
    stale_build = [e for e in stale["plugins"] if e["id"] == "signed-pro"][0]["builds"][0]
    stale_build["sha256"] = "1" * 64
    stale_build.pop("signature")
    index_file.write_text(json.dumps(stale), encoding="utf-8")
    assert signer.apply_signatures(index_file, folder) == 0
    stale_build["signature"] = saved["builds"][0]["signature"]
    index_file.write_text(json.dumps(stale), encoding="utf-8")
    assert by()["signed-pro"]["verified"] is False
    write_index()
    # The catalog must show every permission the archive asks for: a hidden one refuses the install.
    entries["signed-pro"]["permissions"] = []
    write_index()
    signer.apply_signatures(index_file, folder)
    fails("install", "signed-pro", text="permissions the catalog does not show: project.read")
    entries["signed-pro"]["permissions"] = ["project.read"]
    write_index()
    keyfile = base / "author.key"
    assert signer.keygen(keyfile) == pub(signer.read_key(keyfile))
    if os.name != "nt":
        assert (keyfile.stat().st_mode & 0o077) == 0
    try:
        signer.keygen(keyfile)
        raise AssertionError("keygen overwrote a key")
    except SystemExit:
        pass
    os.environ["AIVERSE_STUDIO_TRUST_FILE"] = str(keyless)

    # Dev mode (P5b): install from a folder on this computer, trusted plugins included, reload after edits.
    import shutil
    sys.path.insert(0, str(Path(m.__file__).parent))
    import sdk
    example = base / "dev" / "hello-studio"
    shutil.copytree(Path(m.__file__).resolve().parents[2] / "examples/studio-plugins/hello-studio", example)
    assert sdk.check(example) == ("hello-studio", "1.0.0")
    fails("install_local", str(example), text="Turn on Dev mode")
    assert m.manage("devmode_on")["devMode"] is True
    fails("install_local", "relative/folder", text="full path")
    fails("install_local", str(base / "missing"), text="not found")
    dev = {p["id"]: p for p in m.manage("install_local", str(example))["plugins"]}["hello-studio"]
    assert dev["installed"] == "1.0.0" and dev["local"] and dev["enabled"] and not dev["update"], dev
    assert dev["trust"] == "sandboxed" and dev["permissions"] == ["project.read"], dev
    assert m.read_state(home)["local"]["hello-studio"] == str(example)
    # An edit without a new digest is refused with the fix; after `sdk.py digest` reload picks it up.
    (example / "main.js").write_text((example / "main.js").read_text(encoding="utf-8") + "\n// edited\n", encoding="utf-8")
    fails("reload_local", "hello-studio", text="sdk.py digest")
    script = (example / "main.js").read_bytes()
    (example / "main.js").write_bytes(script.replace(b"\n", b"\r\n"))
    fails("reload_local", "hello-studio", text="CRLF line endings")
    (example / "main.js").write_bytes(script)
    info = json.loads((example / "plugin.json").read_text(encoding="utf-8"))
    info["version"] = "1.0.1"
    (example / "plugin.json").write_text(json.dumps(info), encoding="utf-8")
    sdk.digest(example)
    assert {p["id"]: p for p in m.manage("reload_local", "hello-studio")["plugins"]}["hello-studio"]["installed"] == "1.0.1"
    assert b"// edited" in (home / "hello-studio" / "main.js").read_bytes()
    fails("reload_local", "vision", text="not installed from a folder")
    # A trusted folder plugin that requires a missing plugin is refused; with it installed, it installs.
    trusted = base / "dev" / "dev-tools"
    trusted.mkdir()
    (trusted / "main.js").write_text("export function activate(studio) {}\n", encoding="utf-8")
    (trusted / "plugin.json").write_text(json.dumps(dict(id="dev-tools", title="Dev tools", version="0.1.0",
        abi=m.PLUGIN_ABI, trust="trusted", requires={"hello-studio": ">=1.0.0"}, entry={"ui": "main.js"})), encoding="utf-8")
    sdk.digest(trusted)
    fails("install_local", str(trusted / "main.js"), text="not found")
    with tempfile.TemporaryDirectory() as packed:
        size, digest = sdk.pack(trusted, Path(packed) / "dev-tools.zip")
        assert size > 0 and len(digest) == 64
        assert sorted(zipfile.ZipFile(Path(packed) / "dev-tools.zip").namelist()) == ["dev-tools/main.js", "dev-tools/plugin.json"]
    assert {p["id"]: p for p in m.manage("install_local", str(trusted))["plugins"]}["dev-tools"]["trust"] == "trusted"
    # Dev mode off disables folder installs (and what requires them); enabling them needs Dev mode again.
    off = {p["id"]: p for p in m.manage("devmode_off")["plugins"]}
    assert not off["hello-studio"]["enabled"] and not off["dev-tools"]["enabled"] and off["vision"]["enabled"] is not None
    fails("enable", "hello-studio", text="Turn on Dev mode")
    fails("install_local", str(example), text="Turn on Dev mode")
    m.manage("devmode_on")
    m.manage("enable", "hello-studio")
    m.manage("remove", "dev-tools")
    m.manage("remove", "hello-studio")
    assert m.read_state(home)["local"] == {}, "removal prunes the folder record"

    # A damaged state file reads as empty instead of blocking Studio.
    (home / "state.json").write_text("{broken", encoding="utf-8")
    assert m.read_state(home) == {"schema": 1, "disabled": [], "permissions": {}, "devMode": False, "local": {}}

    # A relative catalog path is refused.
    os.environ["AIVERSE_STUDIO_PLUGIN_CATALOG"] = "index.json"
    assert "absolute" in m.manage("status")["warning"]

# The bundled catalog matches the site index layout and lists every plugin.
bundled = json.loads((Path(m.__file__).parent / "catalog.json").read_text(encoding="utf-8"))
ids = [p["id"] for p in bundled["plugins"]]
assert {"medical-sdk", "hospital-sdk", "vision-sdk"} <= set(ids), ids
assert any(b["target"] == "aiverse-panel-1" for p in bundled["plugins"] for b in p["builds"])
# The shipped trust file parses, keeps chromealex verified and holds only public keys.
os.environ.pop("AIVERSE_STUDIO_TRUST_FILE", None)
shipped = m.trust_config()
assert shipped["authors"].get("chromealex") == "AIVERSE", shipped
# The author key the catalog's signatures.json files are signed with (AIVERSE-PACKAGES 914d683).
assert shipped["keys"]["chromealex"] == ["25o7Y+je0zndX/HVXYGWbVQVfYM9UdslDPuKSYn/QE8="] and m.signing_enforced(shipped), shipped
print("PASS studio plugin manager: catalog listing, panel, native and studio-plugin-1 install, dependencies, enable/disable, update, rollback, removal, signed catalog, Dev mode folder installs")
