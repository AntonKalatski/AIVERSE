"""Per-user Studio plugins from the package catalog (AIVERSE-PACKAGES index.json, the same list as the site).

Only trusted host configuration selects a catalog: AIVERSE_STUDIO_PLUGIN_CATALOG (HTTPS URL or absolute
path), otherwise the catalog the package tool uses. No URL, path or archive member comes from a project
or from the web UI: the UI sends one of the fixed actions and a plugin id that must be in the catalog.

Package layouts (each archive holds one top folder named after the plugin id):
  aiverse-panel-1   <id>/panel.json + <id>/panel.html (+ optional extra windows, each with its sha256).
                    Pure HTML window, no native code. Active right after installation.
  native            <id>/plugin.json with a "files" map of SHA-256 digests (Medical SDK, Hospital SDK).
                    Loaded by the native host at start, so a restart applies the change. Legacy layout.
  aiverse-studio-plugin-1
                    <id>/plugin.json with "trust", "permissions", "entry" (ui script, optional style and a native
                    module per target), "contributes" and a "files" map. Loaded at start. See
                    docs/handoff/studio-html5/plugin-extensions.md.

Per-user state (enabled flags and the permissions accepted at installation) is kept in <home>/state.json.

Signatures (P6). verified-authors.json (shipped with Studio; AIVERSE_STUDIO_TRUST_FILE, an absolute path, replaces it
for hosts and tests) lists verified authors with their Ed25519 public keys:
  {"schema": 3, "authors": [{"github": "chromealex", "name": "AIVERSE", "keys": [b64]}]}
- A build's "signature" signs aiverse_signing.build_message(id, version, target, sha256, size). The digest covers the
  archive, so the plugin.json inside it (trust, permissions, code digests) is signed too. Publishers keep signatures
  in the catalog next to each plugin (<id>/signatures.json, written by sign.py builds --into) and the catalog's index
  generation copies them into the build entries (sign.py apply), so regenerating the index never breaks them.
- Verified author: for an author with keys, a valid signature by one of them; for an author without keys the earlier
  hosting rule (the build downloads from the author's GitHub or the catalog repository) still applies.
- Full access: once any author key is listed, a full-access package (trusted or native) installs only when its build
  is signed by its verified author. Without any keys nothing is enforced (transition).
"""
import base64
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import platform
import re
import ssl
import stat
import sys
import tempfile
import time
import urllib.request
from urllib.parse import urljoin, urlparse
import zipfile

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "pkg"))
import aiverse_pkg as pkg
import aiverse_signing as signing

ACTIONS = ("status", "refresh", "install", "update", "remove", "enable", "disable",
           "devmode_on", "devmode_off", "install_local", "reload_local")
TARGETED = ("install", "update", "remove", "enable", "disable", "reload_local")
LOCAL_PATH_LIMIT = 4096
TARGET = platform.system().lower() + "-" + platform.machine().lower()
PANEL_ABIS = ("aiverse-panel-1",)
NATIVE_ABIS = ("aiverse-medical-1", "aiverse-studio-1")
PLUGIN_ABI = "aiverse-studio-plugin-1"
TRUST = ("sandboxed", "trusted")
PERMISSION_RE = re.compile(r"[a-z][a-z0-9_.:*-]{0,63}")
# Permissions a sandboxed plugin may declare; Studio refuses everything else (apps/studio-web/src/pluginPermissions.ts).
KNOWN_PERMISSION_RE = re.compile(r"project\.read|project\.write|ops:[a-z][a-z0-9_]{0,63}\*?")
RANGE_RE = re.compile(r"(>=|>|<=|<|=)?\s*(\d+\.\d+\.\d+)")
ID_RE = re.compile(r"[a-z0-9][a-z0-9-]{1,62}")
FILE_RE = re.compile(r"[A-Za-z0-9_][A-Za-z0-9_.-]{0,63}")
WINDOW_RE = re.compile(r"[a-z0-9][a-z0-9_-]{0,31}")
SHA_RE = re.compile(r"[0-9a-f]{64}")
OP_RE = re.compile(r"[a-z0-9_]{1,64}")
MANIFEST_LIMIT = 64 << 10
PANEL_LIMIT = 64 << 20
NATIVE_LIMIT = 256 << 20
ARCHIVE_LIMIT = 300 << 20
MEDIA_LIMIT = 16
TEXT_LIMIT = 16 << 10
PROGRESS_FILE = "progress.json"
VERIFIED_FILE = HERE / "verified-authors.json"
LOGO_LIMIT = 64 << 10
LOGO_TYPES = {".svg": "image/svg+xml", ".png": "image/png"}
OWNER_RE = re.compile(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,38})")
TRUST_FILE_ENV = "AIVERSE_STUDIO_TRUST_FILE"


def home():
    override = os.environ.get("AIVERSE_STUDIO_PLUGIN_HOME")
    if override is not None:
        path = Path(override)
        if not path.is_absolute():
            raise ValueError("Plugin home must be absolute")
        return path
    base = Path(os.environ["LOCALAPPDATA"]) / "AIVERSE" if os.name == "nt" else Path.home() / ".aiverse"
    return base / "StudioPlugins"


@contextlib.contextmanager
def exclusive(root):
    root.mkdir(parents=True, exist_ok=True)
    with (root / ".manager.lock").open("a+b") as lock:
        try:
            if os.name == "nt":
                import msvcrt
                lock.seek(0)
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as exc:
            raise ValueError("Plugin Manager is busy. Retry shortly.") from exc
        yield


def digest(data):
    return hashlib.sha256(data).hexdigest()


# ------------------------------------------------------------------ catalog

def build_for(entry):
    """The build this machine can run: a portable HTML panel or a native build for this target."""
    for build in entry.get("builds") or []:
        if build.get("target") in PANEL_ABIS:
            return build, "panel"
    for build in entry.get("builds") or []:
        if build.get("target") == PLUGIN_ABI:
            return build, "plugin"
    for build in entry.get("builds") or []:
        if build.get("target") == TARGET:
            return build, "native"
    return None, ""


def valid_build(build):
    pkg.parse_version(build["version"])
    if (not SHA_RE.fullmatch(build["sha256"]) or not FILE_RE.fullmatch(build["archive"])
            or not build["archive"].endswith(".zip") or not 0 < build["size"] <= ARCHIVE_LIMIT):
        raise ValueError("Invalid plugin release")


def catalog_source():
    return os.environ.get("AIVERSE_STUDIO_PLUGIN_CATALOG") or pkg.index_source()


def read_catalog(root, refresh):
    """Returns (plugins by id, source label, archive URL resolver, warning)."""
    source = catalog_source()
    local = "://" not in source
    if local and not Path(source).is_absolute():
        raise ValueError("Use an HTTPS catalog or an absolute catalog path")
    if not local and not source.startswith("https://"):
        raise ValueError("Use an HTTPS catalog or an absolute catalog path")
    saved = root / ".downloads" / ("catalog-" + digest(source.encode())[:16] + ".json")
    warning = ""
    if local or refresh:
        raw = pkg.fetch_bytes(source)
        index = json.loads(raw)
        if not local:
            saved.parent.mkdir(parents=True, exist_ok=True)
            atomic_write(saved, raw)
    elif saved.is_file():
        raw = saved.read_bytes()
        index = json.loads(raw)
    elif source == pkg.DEFAULT_INDEX:
        raw = (HERE / "catalog.json").read_bytes()
        index = json.loads(raw)
    else:
        raw, index, warning = b"", {"plugins": []}, "Check for updates to read the plugin catalog."
    # The live index may not carry plugin page details yet: keep the bundled ones for the same plugin.
    bundled = {}
    with contextlib.suppress(OSError, ValueError, TypeError, KeyError):
        bundled = {e["id"]: e for e in json.loads((HERE / "catalog.json").read_bytes())["plugins"]}
    plugins = {}
    for entry in index.get("plugins") or []:
        if isinstance(entry, dict) and isinstance(bundled.get(entry.get("id")), dict):
            entry = {**{k: bundled[entry["id"]][k] for k in ("description", "media", "license")
                        if k in bundled[entry["id"]]}, **entry}
        try:
            if not ID_RE.fullmatch(entry["id"]) or not isinstance(entry.get("title"), str):
                raise ValueError("Invalid plugin entry")
            build, kind = build_for(entry)
            if build:
                valid_build(build)
            requires = [r for r in entry.get("requires") or [] if isinstance(r, str) and ID_RE.fullmatch(r)]
            plugins[entry["id"]] = dict(entry, requires=requires, build=build, kind=kind)
        except (KeyError, TypeError, ValueError, pkg.PkgError):
            warning = "Some catalog entries were skipped as invalid."

    def archive_url(build):
        url = build.get("url", "")
        if local:
            return str(Path(source).parent / build["archive"])
        if url.startswith("https://"):
            return url
        return urljoin(source, build["archive"])
    label = (str(Path(source).parent) if local else
             "GitHub · " + pkg.CATALOG_REPO if source == pkg.DEFAULT_INDEX else source.split("/")[2])
    return plugins, label, archive_url, warning


def atomic_write(path, data):
    temp = path.with_name(path.name + ".tmp")
    temp.write_bytes(data)
    temp.replace(path)


# ------------------------------------------------------------------ installed packages

def panel_windows(info):
    windows = info.get("windows")
    if windows is None:
        return [dict(id="main", title=info["title"], file="panel.html", sha256=info["sha256"])]
    out = []
    for window in windows:
        if (not WINDOW_RE.fullmatch(window["id"]) or not FILE_RE.fullmatch(window["file"])
                or not window["file"].endswith(".html") or not SHA_RE.fullmatch(window["sha256"])
                or not isinstance(window["title"], str)):
            raise ValueError("Invalid window in panel.json")
        out.append(window)
    if not out or len({w["id"] for w in out}) != len(out) or len({w["file"] for w in out}) != len(out):
        raise ValueError("Invalid windows in panel.json")
    return out


def plugin_files(info):
    """{file: sha256} of an aiverse-studio-plugin-1 manifest after validating its fields."""
    if info.get("trust") not in TRUST:
        raise ValueError("Plugin trust must be sandboxed or trusted")
    permissions = info.get("permissions", [])
    if not isinstance(permissions, list) or not all(isinstance(p, str) and PERMISSION_RE.fullmatch(p) for p in permissions):
        raise ValueError("Invalid plugin permissions")
    unknown = [p for p in permissions if not KNOWN_PERMISSION_RE.fullmatch(p)]
    if unknown:
        raise ValueError("Unknown plugin permission: " + unknown[0])
    if "minApiVersion" in info and (not isinstance(info["minApiVersion"], str)
                                    or not re.fullmatch(r"(?:0|[1-9][0-9]{0,8})\.(?:0|[1-9][0-9]{0,8})", info["minApiVersion"])):
        raise ValueError("Invalid minApiVersion: expected major.minor")
    if "studio" in info and (not isinstance(info["studio"], str)
                             or not all(RANGE_RE.fullmatch(part.strip()) for part in info["studio"].split())):
        raise ValueError("Invalid Studio version range")
    files = info.get("files")
    if not isinstance(files, dict) or not files:
        raise ValueError("Invalid file list")
    for file, sha in files.items():
        if not FILE_RE.fullmatch(file) or file in ("plugin.json", "panel.json") or not isinstance(sha, str) or not SHA_RE.fullmatch(sha):
            raise ValueError("Invalid file list")
    entry = info.get("entry")
    if not isinstance(entry, dict):
        raise ValueError("Missing plugin entry")
    native = entry.get("native", {})
    if not isinstance(native, dict):
        raise ValueError("Invalid native entry")
    named = [entry.get("ui"), entry.get("style"), *native.values()]
    if not entry.get("ui") and not native:
        raise ValueError("Plugin has no entry")
    for name in named:
        if name is not None and name not in files:
            raise ValueError("Plugin entry is not in the file list")
    if native and info["trust"] != "trusted":
        raise ValueError("A native module needs trust: trusted")
    check_ui_ops(info, entry)
    return files


def check_ui_ops(info, entry):
    """contributes.ops: JS operations of a UI plugin, named under its own prefix (the native loader's rule)."""
    ops = (info.get("contributes") or {}).get("ops")
    if ops is None:
        return
    prefix = str(info.get("id", "")).replace("-", "_") + "_"
    if not isinstance(ops, list) or len(ops) > 32 or (ops and not entry.get("ui")):
        raise ValueError("Invalid plugin operations")
    seen = set()
    for op in ops:
        name = op.get("name") if isinstance(op, dict) else None
        if (not isinstance(name, str) or not OP_RE.fullmatch(name) or not name.startswith(prefix) or name in seen
                or not isinstance(op.get("description"), str) or len(op["description"]) > 1024
                or not isinstance(op.get("schema", {}), dict)):
            raise ValueError("Invalid plugin operation: " + str(name))
        seen.add(name)


def executables(info):
    """Files that must keep the executable bit: legacy *.module and the native entry of a plugin."""
    if info.get("abi") == PLUGIN_ABI:
        return set(((info.get("entry") or {}).get("native") or {}).values())
    return {name for name in info.get("files", {}) if name.endswith(".module")}


def requirements(info):
    """Required plugin ids of an installed manifest: ["id"], [{"id": ...}] or {"id": "range"}."""
    raw = info.get("requires") or []
    items = raw.keys() if isinstance(raw, dict) else (r.get("id") if isinstance(r, dict) else r for r in raw)
    return [r for r in items if isinstance(r, str) and ID_RE.fullmatch(r)]


def read_manifest(directory):
    """(kind, manifest, {owned file: (sha256, limit)}) of an installed or staged package."""
    if directory.is_symlink() or not directory.is_dir():
        raise ValueError("Unexpected installation path")
    for name, kind in (("panel.json", "panel"), ("plugin.json", "native")):
        manifest = directory / name
        if manifest.is_symlink() or not manifest.exists():
            continue
        if not manifest.is_file() or manifest.stat().st_size > MANIFEST_LIMIT:
            raise ValueError("Invalid " + name)
        info = json.loads(manifest.read_bytes())
        if info.get("id") != directory.name.removesuffix(".previous"):
            raise ValueError("Package id and folder differ")
        pkg.parse_version(info["version"])
        if kind == "panel":
            if info.get("abi") not in PANEL_ABIS or not isinstance(info.get("title"), str):
                raise ValueError("Incompatible panel package")
            files = {w["file"]: (w["sha256"], PANEL_LIMIT) for w in panel_windows(info)}
        elif info.get("abi") == PLUGIN_ABI:
            kind = "plugin"
            files = {file: (sha, NATIVE_LIMIT) for file, sha in plugin_files(info).items()}
        else:
            if info.get("abi") not in NATIVE_ABIS or not isinstance(info.get("files"), dict):
                raise ValueError("Incompatible native package")
            if info.get("target", TARGET) != TARGET:
                raise ValueError("Package built for " + str(info.get("target")))
            files = {}
            for file, sha in info["files"].items():
                if not FILE_RE.fullmatch(file) or file in ("plugin.json", "panel.json") or not SHA_RE.fullmatch(sha):
                    raise ValueError("Invalid file list")
                files[file] = (sha, NATIVE_LIMIT)
        return kind, info, files
    raise ValueError("Missing package manifest")


def verify(directory):
    kind, info, files = read_manifest(directory)
    for name, (sha, limit) in files.items():
        file = directory / name
        if file.is_symlink() or not file.is_file() or not 0 < file.stat().st_size <= limit:
            raise ValueError("Invalid " + name)
        if pkg.sha256_file(file) != sha:
            raise ValueError("Checksum mismatch for " + name)
    return kind, info, files


def owned_names(directory):
    kind, _, files = read_manifest(directory)
    return {*files, "panel.json" if kind == "panel" else "plugin.json"}


def check_owned(directory):
    # Never recursively delete a user-controlled directory or unrelated files.
    names = owned_names(directory)
    if any(f.name not in names or f.is_symlink() or not f.is_file() for f in directory.iterdir()):
        raise ValueError("Unrecognized files in " + directory.name)
    return names


def retire(directory):
    """Move a package out of the plugin folder, then delete only its own files."""
    names = check_owned(directory)
    with tempfile.TemporaryDirectory(dir=directory.parent) as temp:
        moved = Path(temp) / directory.name
        directory.rename(moved)
        for name in names:
            (moved / name).unlink(missing_ok=True)
        # check_owned already refused foreign files; one that appears meanwhile goes with the temporary folder.
        with contextlib.suppress(OSError):
            moved.rmdir()


def installed_packages(root):
    out = {}
    if not root.is_dir():
        return out
    for directory in sorted(root.iterdir()):
        if not ID_RE.fullmatch(directory.name) or not directory.is_dir():
            continue
        try:
            kind, info, _ = read_manifest(directory)
            out[directory.name] = dict(kind=kind, version=info["version"], title=info.get("title", directory.name),
                                       requires=requirements(info), warning="",
                                       trust=info.get("trust", "sandboxed" if kind == "panel" else "trusted"),
                                       permissions=list(info.get("permissions", [])))
        except Exception as error:  # damaged package: report it, keep the rest working
            out[directory.name] = dict(kind="", version="unknown", title=directory.name, requires=[], warning=str(error),
                                       trust="", permissions=[])
    return out


def recover(root):
    """Finish or roll back an update that stopped between the two renames."""
    if not root.is_dir():
        return
    for backup in root.glob("*.previous"):
        target = root / backup.name[:-len(".previous")]
        if not ID_RE.fullmatch(target.name):
            continue
        check_owned(backup)
        if target.exists():
            verify(target)
            retire(backup)
        else:
            verify(backup)
            backup.rename(target)


# ------------------------------------------------------------------ progress

class Progress:
    """Download progress for Plugin Manager: <home>/.downloads/progress.json, read by Studio without Python."""

    def __init__(self, root):
        self.path = root / ".downloads" / PROGRESS_FILE
        self.last = 0.0
        self.state = {}

    def report(self, plugin_id, phase, received=0, total=0, force=False):
        now = time.time()
        changed = (plugin_id, phase) != (self.state.get("id"), self.state.get("phase"))
        if not (force or changed or now - self.last >= 0.1):
            return
        self.last = now
        self.state = dict(id=plugin_id, phase=phase, received=int(received), total=int(total), time=now)
        self.path.parent.mkdir(parents=True, exist_ok=True)
        temp = self.path.with_name(PROGRESS_FILE + ".tmp")
        temp.write_text(json.dumps(self.state), encoding="utf-8")
        temp.replace(self.path)

    def clear(self):
        with contextlib.suppress(OSError):
            self.path.unlink()


def fetch(url, dest, expect_sha, expect_size, on_progress):
    """Streams an archive to dest with progress callbacks; the digest is checked before the file is kept."""
    part = dest.with_name(dest.name + ".part")
    received = 0
    try:
        if "://" not in url or url.startswith("file://"):
            source = open(urlparse(url).path if url.startswith("file://") else url, "rb")
        else:
            if pkg.offline():
                raise pkg.PkgError("offline (AIVERSE_PACKAGES_OFFLINE): " + dest.name + " is not in the cache")
            source = urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "aiverse-pkg/1"}), timeout=120)
        on_progress(0, expect_size)  # connected: the "connect" phase ends
        with source, open(part, "wb") as out:
            while True:
                # read1 returns what has arrived (at most 64 KB), so progress moves on a slow link too.
                block = (source.read1 if hasattr(source, "read1") else source.read)(64 << 10)
                if not block:
                    break
                received += len(block)
                if received > expect_size:
                    raise ValueError("Unexpected download size")
                out.write(block)
                on_progress(received, expect_size)
        if received != expect_size or pkg.sha256_file(part) != expect_sha:
            raise ValueError("Downloaded archive does not match the catalog")
        part.replace(dest)
    finally:
        part.unlink(missing_ok=True)


# ------------------------------------------------------------------ install

def stage_archive(archive, plugin_id, stage):
    """Extract only the manifest and the files it lists, after size and digest checks."""
    with zipfile.ZipFile(archive) as z:
        members = {i.filename: i for i in z.infolist() if not i.is_dir()}
        prefix = plugin_id + "/"
        for name in ("panel.json", "plugin.json"):
            item = members.get(prefix + name)
            if item:
                if not 0 < item.file_size <= MANIFEST_LIMIT:
                    raise ValueError("Invalid package size")
                (stage / name).write_bytes(z.read(item))
        kind, info, files = read_manifest(stage)
        run = executables(info)
        for name, (sha, limit) in files.items():
            item = members.get(prefix + name)
            if item is None or not 0 < item.file_size <= limit:
                raise ValueError("Invalid package file " + name)
            data = z.read(item)
            if digest(data) != sha:
                raise ValueError("Checksum mismatch for " + name)
            (stage / name).write_bytes(data)
            if name in run:
                (stage / name).chmod(stat.S_IRWXU | stat.S_IRGRP | stat.S_IXGRP | stat.S_IROTH | stat.S_IXOTH)
    return kind, info


def place(root, plugin_id, stage, version):
    target = root / plugin_id
    if target.is_symlink():
        raise ValueError("Unexpected link in installation")
    if not target.exists():
        stage.rename(target)
        return
    check_owned(target)
    backup = root / (plugin_id + ".previous")
    if backup.exists() or backup.is_symlink():
        raise ValueError("Previous installation needs recovery")
    target.rename(backup)
    try:
        stage.rename(target)
    except BaseException:
        backup.rename(target)
        raise
    retire(backup)


def install(root, catalog, archive_url, plugin_id, chain=(), progress=None, allow_full=None):
    """allow_full(entry): whether this catalog entry may install a full-access (trusted or native) package; the default
    is full_access_allowed with the shipped trust file (see the signature notes above)."""
    if allow_full is None:
        trust = trust_config()
        allow_full = lambda e: full_access_allowed(e, archive_url, trust)
    entry = catalog.get(plugin_id)
    if entry is None:
        raise ValueError("Unknown plugin " + plugin_id)
    if plugin_id in chain:
        raise ValueError("Circular plugin requirement")
    build = entry["build"]
    if not build:
        raise ValueError(entry["title"] + " has no build for " + TARGET)
    installed = installed_packages(root)
    for required in entry["requires"]:
        if required not in installed:
            install(root, catalog, archive_url, required, chain + (plugin_id,), progress, allow_full)
    current = installed.get(plugin_id)
    if current and current["version"] != "unknown" and pkg.parse_version(current["version"]) >= pkg.parse_version(build["version"]):
        return
    cache = root / ".downloads"
    archive = cache / (build["sha256"] + ".zip")
    if not (archive.is_file() and archive.stat().st_size == build["size"] and pkg.sha256_file(archive) == build["sha256"]):
        cache.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=cache) as temp:
            staged = Path(temp) / "download.zip"
            if progress:
                progress.report(plugin_id, "connect", 0, build["size"], force=True)
            fetch(archive_url(build), staged, build["sha256"], build["size"],
                  lambda got, total: progress and progress.report(plugin_id, "download", got, total))
            staged.replace(archive)
    if progress:
        progress.report(plugin_id, "install", build["size"], build["size"], force=True)
    with tempfile.TemporaryDirectory(dir=root) as temp:
        stage = Path(temp) / plugin_id
        stage.mkdir()
        kind, info = stage_archive(archive, plugin_id, stage)
        if info["version"] != build["version"]:
            raise ValueError("Catalog and plugin versions differ")
        if (kind == "panel") != (entry["kind"] == "panel"):
            raise ValueError("Catalog and package types differ")
        if info.get("trust", "sandboxed" if kind == "panel" else "trusted") == "trusted" and not allow_full(entry):
            raise ValueError(entry["title"] + " needs full access, and its build is not signed by a verified author: "
                             "full-access plugins install only with their author's signature.")
        listed = entry.get("permissions")
        extra = sorted(set(info.get("permissions") or []) - set(listed)) if isinstance(listed, list) else []
        if extra:
            raise ValueError(entry["title"] + " asks for permissions the catalog does not show: " + ", ".join(extra))
        place(root, plugin_id, stage, info["version"])
    # Permissions shown before installation are the ones accepted; Studio enforces them per plugin.
    state = read_state(root)
    state["permissions"][plugin_id] = list(info.get("permissions", []))
    write_state(root, state)
    prune_state(root)


def remove(root, catalog, plugin_id):
    target = root / plugin_id
    if not target.exists():
        raise ValueError("Not installed")
    installed = installed_packages(root)
    title = lambda pid: catalog.get(pid, {}).get("title") or installed[pid]["title"]
    for other, item in installed.items():
        needs = set(item["requires"]) | set(catalog.get(other, {}).get("requires", []))
        if other != plugin_id and plugin_id in needs:
            raise ValueError("Remove " + title(other) + " first. It requires " + title(plugin_id) + ".")
    try:
        retire(target)
    finally:
        prune_state(root)


def prune_state(root):
    """Drops disabled flags and permissions of plugins that are no longer installed."""
    installed = installed_packages(root)
    state = read_state(root)
    kept = dict(state, disabled=[d for d in state["disabled"] if d in installed],
                permissions={k: v for k, v in state["permissions"].items() if k in installed},
                local={k: v for k, v in state["local"].items() if k in installed})
    if kept != state:
        write_state(root, kept)


# ------------------------------------------------------------------ Dev mode (P5b)

def set_dev_mode(root, on):
    """Turning Dev mode off also disables every plugin installed from a folder (and plugins that require one), so
    unreviewed code stops running; they stay installed and Dev mode on lets you enable them again."""
    state = read_state(root)
    state["devMode"] = bool(on)
    if not on:
        installed = installed_packages(root)
        off = {i for i in state["local"] if i in installed}
        while True:
            more = {o for o, item in installed.items() if o not in off and off & set(item["requires"])}
            if not more:
                break
            off |= more
        state["disabled"] = sorted(set(state["disabled"]) | off)
    write_state(root, state)


def local_folder(path):
    folder = Path(path or "")
    if not folder.is_absolute() or len(str(folder)) > LOCAL_PATH_LIMIT or "\n" in str(folder):
        raise ValueError("Choose the plugin folder by its full path")
    if folder.is_symlink() or not folder.is_dir():
        raise ValueError("Plugin folder not found")
    manifest = folder / "plugin.json"
    if manifest.is_symlink() or not manifest.is_file() or not 0 < manifest.stat().st_size <= MANIFEST_LIMIT:
        raise ValueError("The folder has no plugin.json (aiverse-studio-plugin-1)")
    return folder, manifest


def stage_folder(folder, manifest, stage_root):
    """Copies plugin.json and exactly the files it lists into stage_root/<id>, then checks every digest."""
    info = json.loads(manifest.read_bytes())
    plugin_id = info.get("id") if isinstance(info, dict) else None
    if not isinstance(plugin_id, str) or not ID_RE.fullmatch(plugin_id):
        raise ValueError("Invalid plugin id in plugin.json")
    if info.get("abi") != PLUGIN_ABI:
        raise ValueError("Dev mode installs aiverse-studio-plugin-1 packages")
    stage = stage_root / plugin_id
    stage.mkdir()
    (stage / "plugin.json").write_bytes(manifest.read_bytes())
    _, info, files = read_manifest(stage)
    run = executables(info)
    for name, (_, limit) in files.items():
        source = folder / name
        if source.is_symlink() or not source.is_file() or not 0 < source.stat().st_size <= limit:
            raise ValueError("Missing or invalid plugin file " + name + " (run sdk.py digest after editing)")
        (stage / name).write_bytes(source.read_bytes())
        if name in run:
            (stage / name).chmod(stat.S_IRWXU | stat.S_IRGRP | stat.S_IXGRP | stat.S_IROTH | stat.S_IXOTH)
    try:
        verify(stage)
    except ValueError as error:
        crlf = any(b"\r\n" in (folder / name).read_bytes() for name in files)
        hint = (" (files have CRLF line endings: check out with LF, e.g. git core.autocrlf=false, or run sdk.py digest)"
                if crlf else " (run sdk.py digest after editing)")
        raise ValueError(str(error) + hint) from error
    return plugin_id, info, stage


def install_local(root, path):
    """Dev mode: installs (or replaces) a plugin from a folder on this computer, trusted ones included. The folder is
    remembered for reload_local. Required plugins must already be installed."""
    state = read_state(root)
    if not state["devMode"]:
        raise ValueError("Turn on Dev mode in Plugin Manager to install a plugin from a folder")
    folder, manifest = local_folder(path)
    root.mkdir(parents=True, exist_ok=True)
    installed = installed_packages(root)
    with tempfile.TemporaryDirectory(dir=root) as temp:
        plugin_id, info, stage = stage_folder(folder, manifest, Path(temp))
        missing = [r for r in (info.get("requires") or {}) if r not in installed]
        if missing:
            raise ValueError("Install " + ", ".join(sorted(missing)) + " first")
        place(root, plugin_id, stage, info["version"])
    state = read_state(root)
    state["permissions"][plugin_id] = list(info.get("permissions", []))
    state["local"][plugin_id] = str(folder)
    write_state(root, state)
    prune_state(root)
    return plugin_id


def reload_local(root, plugin_id):
    folder = read_state(root)["local"].get(plugin_id)
    if not folder:
        raise ValueError("This plugin was not installed from a folder")
    return install_local(root, folder)


# ------------------------------------------------------------------ enable / disable

STATE_LIMIT = 256 << 10


def read_state(root):
    """{"schema": 1, "disabled": [id], "permissions": {id: [permission]}, "devMode": bool, "local": {id: folder}};
    a damaged file reads as empty. local: plugins installed from a folder in Dev mode (absolute paths, this user only)."""
    state = {"schema": 1, "disabled": [], "permissions": {}, "devMode": False, "local": {}}
    path = root / "state.json"
    try:
        if path.is_file() and not path.is_symlink() and path.stat().st_size <= STATE_LIMIT:
            data = json.loads(path.read_bytes())
            state["disabled"] = sorted({d for d in data.get("disabled", []) if isinstance(d, str) and ID_RE.fullmatch(d)})
            state["permissions"] = {k: [p for p in v if isinstance(p, str) and PERMISSION_RE.fullmatch(p)]
                                    for k, v in (data.get("permissions") or {}).items()
                                    if isinstance(k, str) and ID_RE.fullmatch(k) and isinstance(v, list)}
            state["devMode"] = data.get("devMode") is True
            state["local"] = {k: v for k, v in (data.get("local") or {}).items()
                              if isinstance(k, str) and ID_RE.fullmatch(k) and isinstance(v, str)
                              and 0 < len(v) <= LOCAL_PATH_LIMIT and Path(v).is_absolute()}
    except (OSError, ValueError, AttributeError):
        pass
    return state


def write_state(root, state):
    root.mkdir(parents=True, exist_ok=True)
    path = root / "state.json"
    if path.is_symlink():
        raise ValueError("Unexpected link in plugin state")
    temp = root / "state.json.tmp"
    temp.write_text(json.dumps(state, indent=1, sort_keys=True), encoding="utf-8")
    temp.replace(path)


def set_enabled(root, catalog, plugin_id, enabled):
    installed = installed_packages(root)
    if plugin_id not in installed:
        raise ValueError("Not installed")
    state = read_state(root)
    disabled = set(state["disabled"])
    title = lambda pid: catalog.get(pid, {}).get("title") or installed.get(pid, {}).get("title", pid)
    if enabled:
        if plugin_id in state["local"] and not state["devMode"]:
            raise ValueError("Turn on Dev mode to enable a plugin installed from a folder")
        for required in installed[plugin_id]["requires"]:
            if required not in installed or required in disabled:
                raise ValueError("Enable " + title(required) + " first. " + title(plugin_id) + " requires it.")
        disabled.discard(plugin_id)
    else:
        for other, item in installed.items():
            if other != plugin_id and other not in disabled and plugin_id in item["requires"]:
                raise ValueError("Disable " + title(other) + " first. It requires " + title(plugin_id) + ".")
        disabled.add(plugin_id)
    state["disabled"] = sorted(disabled)
    write_state(root, state)


# ------------------------------------------------------------------ status

def text(value):
    """Localized catalog text: {language: text} or a plain string."""
    if isinstance(value, dict):
        return {k: v[:TEXT_LIMIT] for k, v in value.items() if isinstance(k, str) and len(k) <= 8 and isinstance(v, str)}
    return {"en": value[:TEXT_LIMIT]} if isinstance(value, str) else {}


def https(value):
    """An https URL without credentials, or an empty string."""
    if not isinstance(value, str) or len(value) > 2048:
        return ""
    url = urlparse(value)
    return value if url.scheme == "https" and url.hostname and not url.username and not url.password else ""


def github_owner(url):
    """The GitHub account that hosts an https URL (github.com or raw.githubusercontent.com), lower case, or ""."""
    if not https(url):
        return ""
    parts = urlparse(url)
    owner = parts.path.strip("/").split("/")[0] if parts.hostname in ("github.com", "raw.githubusercontent.com") else ""
    return owner.lower() if OWNER_RE.fullmatch(owner) else ""


def trust_config():
    """Verified authors {account: name} and their signing keys {account: [b64]}.
    From verified-authors.json next to this script (or AIVERSE_STUDIO_TRUST_FILE); chromealex if it is unreadable."""
    path = os.environ.get(TRUST_FILE_ENV) or ""
    path = Path(path) if Path(path).is_absolute() else VERIFIED_FILE
    try:
        data = json.loads(path.read_bytes())
        authors, keys = {}, {}
        for a in data["authors"]:
            if isinstance(a, dict) and isinstance(a.get("github"), str) and OWNER_RE.fullmatch(a["github"]):
                account = a["github"].lower()
                name = a.get("name") if isinstance(a.get("name"), str) and a.get("name") else a["github"]
                authors[account] = name[:64]
                keys[account] = [k for k in a.get("keys") or [] if signing.unb64(k, 32)]
        return dict(authors=authors, keys=keys)
    except (OSError, ValueError, TypeError, KeyError):
        return dict(authors={"chromealex": "AIVERSE"}, keys={})


def signing_enforced(trust):
    """Full access needs an author signature once any verified author has a key."""
    return any(trust["keys"].values())


def full_access_allowed(entry, archive_url, trust):
    """Whether this machine's build of a catalog entry may install with full access."""
    if not signing_enforced(trust):
        return True
    author = github_owner(entry.get("repository"))
    build = entry.get("build")
    return bool(build) and author in trust["authors"] and build_signed(entry, build, trust["keys"].get(author) or [])


def verified_authors():
    """{github account: display name} of verified authors."""
    return trust_config()["authors"]


def build_signed(entry, build, author_keys):
    """True when the build carries a valid signature by one of the author's keys."""
    message = signing.build_message(entry.get("id", ""), build.get("version", ""), build.get("target", ""),
                                    build.get("sha256", ""), build.get("size", 0) if isinstance(build.get("size"), int) else -1)
    return any(signing.verify_b64(k, message, build.get("signature")) for k in author_keys)


def author_of(entry, archive_url, authors, keys=None):
    """(author, verified). The author is the GitHub owner of the plugin's repository, never a field the entry claims.
    An author with signing keys is verified by a valid build signature (any listed build when this machine has none).
    Otherwise verified means: the author is in verified-authors.json and this machine's build downloads from that
    account's GitHub (or from the package catalog repository); a plugin without a build here goes by its repository."""
    author = github_owner(entry.get("repository"))
    if author not in authors:
        return author, False
    author_keys = (keys or {}).get(author) or []
    build = entry.get("build")
    if author_keys:
        builds = [build] if build else [b for b in entry.get("builds") or [] if isinstance(b, dict)]
        return author, any(build_signed(entry, b, author_keys) for b in builds)
    if not build:
        return author, True
    try:
        host = github_owner(archive_url(build))
    except (KeyError, TypeError, ValueError):
        host = ""
    return author, host in (author, pkg.CATALOG_REPO.split("/")[0].lower())


def logo_file(root, url):
    suffix = Path(urlparse(url).path).suffix.lower()
    return root / ".downloads" / "logos" / (digest(url.encode())[:24] + suffix) if suffix in LOGO_TYPES else None


def valid_logo(data, suffix):
    if not 0 < len(data) <= LOGO_LIMIT:
        return False
    return data.startswith(b"\x89PNG\r\n\x1a\n") if suffix == ".png" else b"<svg" in data[:4096]


def cached_logo(root, url):
    """A logo the last refresh saved, as a data URL so the list draws it in its first frame; else the https URL."""
    url = https(url)
    path = logo_file(root, url) if url else None
    with contextlib.suppress(OSError):
        if path and path.is_file() and not path.is_symlink():
            data = path.read_bytes()
            if valid_logo(data, path.suffix):
                return "data:" + LOGO_TYPES[path.suffix] + ";base64," + base64.b64encode(data).decode()
    return url


def cache_logos(root, catalog):
    """Refresh saves missing logos (https, .svg or .png, at most 64 KB); a failure keeps the URL."""
    for entry in catalog.values():
        for url in (https(entry.get("logo")), https(entry.get("logo-dark"))):
            path = logo_file(root, url) if url else None
            if not path or path.is_file() or pkg.offline():
                continue
            with contextlib.suppress(Exception):
                request = urllib.request.Request(url, headers={"User-Agent": "aiverse-pkg/1"})
                with urllib.request.urlopen(request, timeout=10) as response:
                    data = response.read(LOGO_LIMIT + 1)
                if valid_logo(data, path.suffix):
                    path.parent.mkdir(parents=True, exist_ok=True)
                    temp = path.with_name(path.name + ".tmp")
                    temp.write_bytes(data)
                    temp.replace(path)


def media(entry):
    """Screenshots and videos for the plugin page: [{type: image|video, url, poster, caption}], https only."""
    out = []
    for item in entry.get("media") or []:
        if not isinstance(item, dict) or item.get("type") not in ("image", "video") or not https(item.get("url")):
            continue
        out.append(dict(type=item["type"], url=item["url"], poster=https(item.get("poster")), caption=text(item.get("caption"))))
        if len(out) == MEDIA_LIMIT:
            break
    return out


def status(root, refresh=False):
    warning = ""
    try:
        catalog, source, archive_url, warning = read_catalog(root, refresh)
    except Exception as error:
        if refresh:
            raise
        catalog, source, archive_url, warning = {}, "", None, str(error)
    trust = trust_config()
    authors = trust["authors"]
    if refresh:
        cache_logos(root, catalog)
    installed = installed_packages(root)
    state = read_state(root)
    disabled = set(state["disabled"])
    plugins = []
    for plugin_id in [*catalog, *(i for i in installed if i not in catalog)]:
        entry = catalog.get(plugin_id, {})
        local = installed.get(plugin_id)
        build = entry.get("build")
        version = local["version"] if local else ""
        latest = build["version"] if build else ""
        author, verified = author_of(entry, archive_url, authors, trust["keys"]) if entry else ("", False)
        update = bool(local and build and version != "unknown"
                      and pkg.parse_version(latest) > pkg.parse_version(version))
        plugins.append(dict(
            id=plugin_id, title=entry.get("title") or (local or {}).get("title", plugin_id),
            summary=text(entry.get("summary")), note=text(entry.get("note")),
            repository=https(entry.get("repository")),
            author=author, authorName=authors.get(author, author), verified=verified,
            signed=bool(build) and build_signed(entry, build, trust["keys"].get(author) or []),
            description=text(entry.get("description")), media=media(entry),
            logo=cached_logo(root, entry.get("logo")), logoDark=cached_logo(root, entry.get("logo-dark")),
            credit=entry.get("credit", "")[:512] if isinstance(entry.get("credit"), str) else "",
            license=entry.get("license", "")[:64] if isinstance(entry.get("license"), str) else "",
            status=entry.get("status", "") if entry.get("status") in ("released", "preview", "planned") else "",
            platform=(build or {}).get("platform", "") if isinstance((build or {}).get("platform"), str) else "",
            release=https((build or {}).get("release")),
            requiredBy=[o for o, item in installed.items() if plugin_id in item["requires"]],
            kind=(local or {}).get("kind") or entry.get("kind", ""), requires=entry.get("requires") or (local or {}).get("requires", []),
            installed=version, latest=latest, size=build["size"] if build else 0,
            update=update and plugin_id not in state["local"],  # a folder install is updated by reload_local
            available=bool(build), listed=plugin_id in catalog, warning=(local or {}).get("warning", ""),
            enabled=bool(local) and plugin_id not in disabled,
            local=bool(local) and plugin_id in state["local"],
            trust=(local or {}).get("trust") or entry.get("trust", ""),
            permissions=(local or {}).get("permissions") or [p for p in entry.get("permissions") or []
                                                             if isinstance(p, str) and PERMISSION_RE.fullmatch(p)]))
    if any((root / (p["id"] + ".previous")).exists() for p in plugins):
        warning = "Interrupted update. Check for updates to recover."
    # signing: whether this Studio requires an author signature for full-access installs.
    # devMode: plugins may be installed from a folder on this computer (install_local), trusted ones included.
    return dict(target=TARGET, source=source, warning=warning, plugins=plugins, signing=signing_enforced(trust),
                devMode=state["devMode"])


def manage(action, plugin_id=""):
    if action not in ACTIONS:
        raise ValueError("Unknown plugin action")
    if action in TARGETED and not ID_RE.fullmatch(plugin_id or ""):
        raise ValueError("Invalid plugin id")
    # install_local takes the plugin folder (absolute path) in place of an id.
    root = home()
    if action == "status":
        return status(root)
    if action == "refresh":
        # The catalog download runs without the folder lock, so enable, disable and remove never wait for the
        # network. Recovery of an interrupted update still needs the lock; a busy folder skips it this time.
        try:
            with exclusive(root):
                recover(root)
        except ValueError as exc:
            if not str(exc).startswith("Plugin Manager is busy"):
                raise
        return status(root, refresh=True)
    recover(root)
    if action in ("devmode_on", "devmode_off"):
        set_dev_mode(root, action == "devmode_on")
        return status(root)
    if action == "install_local":
        install_local(root, plugin_id)
        return status(root)
    if action == "reload_local":
        reload_local(root, plugin_id)
        return status(root)
    if action == "remove":
        catalog = {}
        with contextlib.suppress(Exception):
            catalog = read_catalog(root, False)[0]
        remove(root, catalog, plugin_id)
        return status(root)
    if action in ("enable", "disable"):
        catalog = {}
        with contextlib.suppress(Exception):
            catalog = read_catalog(root, False)[0]
        set_enabled(root, catalog, plugin_id, action == "enable")
        return status(root)
    catalog, _, archive_url, _ = read_catalog(root, False)
    if action == "update":
        local = installed_packages(root).get(plugin_id)
        build = catalog.get(plugin_id, {}).get("build")
        if not local or not build or (local["version"] != "unknown"
                                      and pkg.parse_version(build["version"]) <= pkg.parse_version(local["version"])):
            raise ValueError("No newer compatible release")
    elif plugin_id in installed_packages(root):
        raise ValueError("Already installed")
    root.mkdir(parents=True, exist_ok=True)
    progress = Progress(root)
    try:
        install(root, catalog, archive_url, plugin_id, progress=progress)
    finally:
        progress.clear()
    return status(root)


if __name__ == "__main__":
    try:
        # Python.org macOS builds may have no CA bundle until Install Certificates runs.
        if (sys.platform == "darwin" and not ssl.get_default_verify_paths().cafile
                and Path("/etc/ssl/cert.pem").is_file()):
            os.environ.setdefault("SSL_CERT_FILE", "/etc/ssl/cert.pem")
        if len(sys.argv) not in (3, 4) or sys.argv[1] != "--json" or sys.argv[2] not in ACTIONS:
            raise ValueError("Invalid plugin operation")
        action, plugin = sys.argv[2], (sys.argv[3] if len(sys.argv) == 4 else "")
        lock = contextlib.nullcontext() if action in ("status", "refresh") else exclusive(home())
        with lock, contextlib.redirect_stdout(io.StringIO()):
            result = manage(action, plugin)
        print(json.dumps({"result": result}))
    except Exception as error:
        print(json.dumps({"error": str(error)}))
        sys.exit(1)
