"""Durable, provider-independent debug feedback mailbox. Not a game authority."""
import base64
import hashlib
import hmac
import json
import re
import secrets
import sqlite3
import time
from contextlib import contextmanager

MAX_IMAGE = 8 * 1024 * 1024
MAX_PATCH = 16 * 1024 * 1024
MAX_CONTEXT = 128 * 1024
MAX_FEEDBACK = 128
MAX_PATCHES = 128
MAX_SESSIONS = 128
MAX_SESSION_BYTES = 64 * 1024 * 1024
MAX_TOTAL_BYTES = 512 * 1024 * 1024
PATCH_KINDS = {"PresentationSettings", "Material", "Texture", "ShaderGraph",
               "Animation", "Effect", "Ui", "Object",
               "Model", "Sound", "Logic"}
# Stage 36: what the owner may choose for a Logic proposal on a device that never loads code (Android, iOS).
# "preview" = check now with the data equivalent (never persisted); "relaunch" = rebuild with the C++ module and
# check from the same tick (relaunch bundle upload).
PATCH_OPTIONS = ("preview", "relaunch")
RELAUNCH_MAGIC = b"LPRLN1\n"
MAX_RELAUNCH_HEADER = 512 * 1024
MAX_RELAUNCH_SAVE = 15 * 1024 * 1024
MAX_RELAUNCH = len(RELAUNCH_MAGIC) + 4 + MAX_RELAUNCH_HEADER + MAX_RELAUNCH_SAVE
MAX_PARITY_REPORT = 64 * 1024
# livepatch-web-code (4.2.0): a web Debug build loads a rebuilt project module as a WebAssembly side module. The agent
# uploads the .wasm here; the device fetches it by the hash its code:<id> proposal names. Browsers refuse synchronous
# compilation of a module above 8 MiB on the main thread, so that is the limit.
MAX_MODULE = 8 * 1024 * 1024
MODULE_ID = re.compile(r"[a-z][a-z0-9_]{0,47}")


def wasm_side_module(data):
    """A WebAssembly binary (magic, version 1) whose first section is the dylink.0 custom section of a side module."""
    if len(data) < 8 + 2 + 8 or data[:8] != b"\0asm\x01\0\0\0" or data[8] != 0:
        return False
    i, size, shift = 9, 0, 0
    while i < len(data) and i < 14:
        b = data[i]; i += 1
        size |= (b & 0x7F) << shift; shift += 7
        if not b & 0x80:
            break
    else:
        return False
    if i >= len(data) or i + size > len(data):
        return False
    n = data[i]
    return n == 8 and data[i + 1:i + 9] == b"dylink.0"


class BridgeError(ValueError):
    pass


def twin_with_cpp(path, files):
    """LivePatch Stage 39: a module's Lua twin may be carried over only together with that module's C++ change."""
    parts = path.split("/")
    if len(parts) < 2 or parts[0] != "native" or not parts[-1].endswith(".twin.lua"):
        return False
    folder = "/".join(parts[:-1]) + "/"

    def same_module(other):
        # a twin at the native/ root belongs to the C++ at that root; a module folder covers its subfolders
        return other.startswith(folder) and (len(parts) > 2 or "/" not in other[len(folder):])
    return any(isinstance(g, dict) and isinstance(g.get("path"), str) and same_module(g["path"])
               and g["path"].endswith((".cpp", ".cc", ".h", ".hpp")) for g in files)


def require(condition, message):
    if not condition:
        raise BridgeError(message)


def hex_id(value, size):
    return isinstance(value, str) and re.fullmatch(r"[0-9a-f]{%d}" % size, value) is not None


def number(value):
    return type(value) is int and 0 <= value <= 2**63 - 1


def target_id(value):
    return (isinstance(value, str) and re.fullmatch(r"[A-Za-z0-9_:\-][A-Za-z0-9_.:\-]{0,191}", value)
            and ".." not in value and not value.endswith("."))


MAX_PROJECT_FILES = 256
# LivePatch Stage 45: an accepted lua:<id> twin edit is ported to C++ and proven equal before it counts as carried.
MIN_TWIN_PARITY_TICKS = 300


def lua_twin_module(target):
    """Module id of a Kind Logic lua:<id> target, else None."""
    if not isinstance(target, str) or not target.startswith("lua:"):
        return None
    module = target[4:]
    return module if re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]{0,63}", module) else None


def twin_payload(payload):
    """The accepted twin source bytes, or None for "static" (back to the C++ hooks: nothing to port)."""
    data = bytes(payload)
    return None if data.strip() == b"static" else data


def twin_parity_ok(report, module):
    """The aiverse_headless --lua-twin-parity report proves the ported C++ equals the accepted twin."""
    return (isinstance(report, dict) and report.get("ok") is True and type(report.get("ticks")) is int
            and report["ticks"] >= MIN_TWIN_PARITY_TICKS and isinstance(report.get("twinned"), list)
            and module in report["twinned"] and module not in (report.get("refused") or [])
            and report.get("firstDivergence", -1) == -1)


def project_path(value):
    """Repository-relative project path: no absolute, drive, backslash or parent escapes."""
    return (isinstance(value, str) and 0 < len(value) <= 240 and "\\" not in value and ":" not in value
            and not value.startswith("/") and all(part not in ("", ".", "..") for part in value.split("/"))
            and re.fullmatch(r"[A-Za-z0-9_./\-]+", value) is not None)


def decode(value, limit):
    require(isinstance(value, str) and len(value) <= ((limit + 2) // 3) * 4, "payload too large")
    try:
        result = base64.b64decode(value, validate=True)
    except (ValueError, TypeError):
        raise BridgeError("invalid base64") from None
    require(0 < len(result) <= limit, "invalid payload size")
    return result


def png(value):
    result = decode(value, MAX_IMAGE)
    require(result[:8] == b"\x89PNG\r\n\x1a\n" and len(result) >= 33
            and result[8:16] == b"\x00\x00\x00\x0dIHDR", "not a PNG header")
    w = int.from_bytes(result[16:20], "big")
    h = int.from_bytes(result[20:24], "big")
    require(0 < w <= 4096 and 0 < h <= 4096 and w*h <= 8388608, "invalid image extent")
    # Opaque bytes; full PNG decoding/validation is the recipient's responsibility.
    return result


def digest(value):
    return hashlib.sha256(value).hexdigest()


# Short pairing code typed on a phone: 8 symbols of an unambiguous 31-symbol alphabet
# (about 40 bits), shown as XXXX-XXXX. Single use, five minutes, and the TLS gateway limits
# failed redemptions, so guessing is bounded. Legacy 32-hex codes are still redeemed.
PAIRING_ALPHABET = "ABCDEFGHJKMNPQRSTUVWXYZ23456789"
PAIRING_LENGTH = 8
MAX_NOTE = 1024


def new_pairing_code():
    return "".join(secrets.choice(PAIRING_ALPHABET) for _ in range(PAIRING_LENGTH))


def normalize_pairing_code(value):
    """Canonical form of a typed code (case, spaces and dashes ignored), or None."""
    if not isinstance(value, str) or len(value) > 64:
        return None
    if hex_id(value, 32):
        return value
    code = "".join(ch for ch in value.upper() if ch not in " -")
    if len(code) == PAIRING_LENGTH and all(ch in PAIRING_ALPHABET for ch in code):
        return code
    return None


def proposal_auth_message(feedback_id, envelope, expires, options=()):
    """Canonical ASCII fields. Device bearer is a session-scoped MAC key.
    Stage 36: owner options (if any) are covered by the MAC as a last line "options:a,b"."""
    s = envelope["scope"]
    fields = ["AIVERSE-BRIDGE-PROPOSAL-1", feedback_id, s["buildSha"],
              s["projectHash"], s["sessionId"], str(s["runtimeEpoch"]),
              envelope["patchId"], envelope["payloadSha256"],
              str(envelope["baseRevision"]), str(envelope["tick"]),
              envelope["kind"], envelope["target"], str(expires)]
    if options:
        fields.append("options:" + ",".join(options))
    return "\n".join(fields).encode("ascii")


def patch_options(value, kind):
    """None/[] = no choice (apply as before). Otherwise a subset of PATCH_OPTIONS in canonical order, Logic only."""
    if value is None or value == []:
        return ()
    require(isinstance(value, list) and all(isinstance(v, str) for v in value)
            and len(set(value)) == len(value) and set(value) <= set(PATCH_OPTIONS), "invalid patch options")
    require(kind == "Logic", "options apply to Logic proposals only")
    return tuple(o for o in PATCH_OPTIONS if o in value)


def parse_relaunch(data):
    """Validate an LPRLN1 relaunch bundle (engine/livepatch/Relaunch.h). Returns the header."""
    require(isinstance(data, (bytes, bytearray)) and len(data) <= MAX_RELAUNCH
            and data[:len(RELAUNCH_MAGIC)] == RELAUNCH_MAGIC and len(data) >= len(RELAUNCH_MAGIC) + 4,
            "not a relaunch bundle")
    at = len(RELAUNCH_MAGIC)
    n = int.from_bytes(data[at:at + 4], "little")
    at += 4
    require(0 < n <= MAX_RELAUNCH_HEADER and len(data) - at >= n, "invalid relaunch header size")
    try:
        header = json.loads(bytes(data[at:at + n]).decode("utf-8"))
    except (ValueError, UnicodeError):
        raise BridgeError("invalid relaunch header") from None
    keys = {"version", "patchId", "buildSha", "projectHash", "tick", "checksum", "stateChecksum",
            "saveBytes", "saveSha256", "preview"}
    require(isinstance(header, dict) and set(header) == keys and header["version"] == 1
            and hex_id(header["patchId"], 32) and hex_id(header["buildSha"], 40)
            and hex_id(header["projectHash"], 64) and number(header["tick"]) and header["tick"] <= 2**32 - 1
            and hex_id(header["checksum"], 16) and hex_id(header["stateChecksum"], 16)
            and number(header["saveBytes"]) and 0 < header["saveBytes"] <= MAX_RELAUNCH_SAVE
            and hex_id(header["saveSha256"], 64), "invalid relaunch identity")
    save = bytes(data[at + n:])
    require(len(save) == header["saveBytes"] and digest(save) == header["saveSha256"], "relaunch save mismatch")
    preview = header["preview"]
    require(preview is None or (isinstance(preview, dict) and preview.get("tick") == header["tick"]
            and isinstance(preview.get("state"), list) and 0 < len(preview["state"]) <= 300),
            "invalid preview trace")
    return header


def encode(value):
    return base64.b64encode(value).decode("ascii")


class Store:
    def __init__(self, path):
        self.path = str(path)
        with self.transaction() as db:
            db.executescript("""
                CREATE TABLE IF NOT EXISTS bridge_sessions(
                    id TEXT PRIMARY KEY, build TEXT NOT NULL, project TEXT NOT NULL,
                    expires INTEGER NOT NULL, revoked INTEGER NOT NULL DEFAULT 0);
                CREATE TABLE IF NOT EXISTS bridge_tokens(
                    hash TEXT PRIMARY KEY, session TEXT NOT NULL REFERENCES bridge_sessions(id),
                    role TEXT NOT NULL CHECK(role IN ('agent','device')));
                CREATE TABLE IF NOT EXISTS bridge_bound_device(
                    session TEXT PRIMARY KEY REFERENCES bridge_sessions(id));
                CREATE TABLE IF NOT EXISTS bridge_pairing(
                    hash TEXT PRIMARY KEY, session TEXT NOT NULL UNIQUE REFERENCES bridge_sessions(id),
                    expires INTEGER NOT NULL);
                CREATE TABLE IF NOT EXISTS bridge_feedback(
                    session TEXT NOT NULL REFERENCES bridge_sessions(id), id TEXT NOT NULL,
                    epoch INTEGER NOT NULL, serial INTEGER NOT NULL, tick INTEGER NOT NULL,
                    revision INTEGER NOT NULL, task TEXT NOT NULL, original BLOB NOT NULL,
                    marked BLOB NOT NULL, content_hash TEXT NOT NULL, created INTEGER NOT NULL,
                    PRIMARY KEY(session,id));
                CREATE TABLE IF NOT EXISTS bridge_patches(
                    session TEXT NOT NULL, id TEXT NOT NULL, feedback TEXT NOT NULL,
                    envelope TEXT NOT NULL, payload BLOB NOT NULL, created INTEGER NOT NULL,
                    status TEXT NOT NULL DEFAULT 'queued', receipt TEXT NOT NULL DEFAULT '',
                    options TEXT NOT NULL DEFAULT '', choice TEXT NOT NULL DEFAULT '',
                    origin TEXT NOT NULL DEFAULT 'agent', note TEXT NOT NULL DEFAULT '',
                    PRIMARY KEY(session,id),
                    FOREIGN KEY(session,feedback) REFERENCES bridge_feedback(session,id));
                CREATE TABLE IF NOT EXISTS bridge_project_patches(
                    session TEXT NOT NULL, patch TEXT NOT NULL, manifest TEXT NOT NULL,
                    diff BLOB NOT NULL, status TEXT NOT NULL DEFAULT 'proposed',
                    commit_sha TEXT NOT NULL DEFAULT '', build TEXT NOT NULL DEFAULT '',
                    created INTEGER NOT NULL, PRIMARY KEY(session,patch),
                    FOREIGN KEY(session,patch) REFERENCES bridge_patches(session,id));
                CREATE TABLE IF NOT EXISTS bridge_relaunch(
                    session TEXT NOT NULL, patch TEXT NOT NULL, tick INTEGER NOT NULL,
                    bundle BLOB NOT NULL, sha TEXT NOT NULL, status TEXT NOT NULL DEFAULT 'uploaded',
                    build TEXT NOT NULL DEFAULT '', report TEXT NOT NULL DEFAULT '',
                    created INTEGER NOT NULL, PRIMARY KEY(session,patch),
                    FOREIGN KEY(session,patch) REFERENCES bridge_patches(session,id));
                CREATE TABLE IF NOT EXISTS bridge_modules(
                    session TEXT NOT NULL REFERENCES bridge_sessions(id), sha TEXT NOT NULL,
                    module TEXT NOT NULL, bytes BLOB NOT NULL, created INTEGER NOT NULL,
                    PRIMARY KEY(session,sha));
            """)
            # Stage 36 columns on a store created by an earlier version.
            columns = {r[1] for r in db.execute("PRAGMA table_info(bridge_patches)")}
            for column, default in (("options", "''"), ("choice", "''"), ("origin", "'agent'"), ("note", "''")):
                if column not in columns:
                    db.execute("ALTER TABLE bridge_patches ADD COLUMN " + column + " TEXT NOT NULL DEFAULT " + default)
            columns = {r[1] for r in db.execute("PRAGMA table_info(bridge_project_patches)")}
            if "parity" not in columns:
                db.execute("ALTER TABLE bridge_project_patches ADD COLUMN parity TEXT NOT NULL DEFAULT ''")

    @contextmanager
    def transaction(self):
        db = sqlite3.connect(self.path, timeout=10)
        db.row_factory = sqlite3.Row
        db.execute("PRAGMA foreign_keys=ON")
        try:
            db.execute("BEGIN IMMEDIATE")
            yield db
            db.commit()
        except BaseException:
            db.rollback()
            raise
        finally:
            db.close()

    def create_session(self, build, project, ttl=3600):
        """Operator-only, never registered as an MCP tool."""
        require(hex_id(build, 40) and hex_id(project, 64), "invalid build/project identity")
        require(number(ttl) and 60 <= ttl <= 86400, "invalid session lifetime")
        sid, agent, device = secrets.token_hex(16), secrets.token_hex(32), secrets.token_hex(32)
        expires = int(time.time()) + ttl
        with self.transaction() as db:
            require(db.execute("SELECT COUNT(*) FROM bridge_sessions").fetchone()[0] < MAX_SESSIONS,
                    "session capacity reached; operator must purge old sessions")
            db.execute("INSERT INTO bridge_sessions VALUES(?,?,?,?,0)", (sid, build, project, expires))
            db.executemany("INSERT INTO bridge_tokens VALUES(?,?,?)",
                           [(digest(t.encode()), sid, r) for t, r in [(agent,"agent"),(device,"device")]])
        return {"session":sid, "agent_token":agent, "device_token":device, "expires":expires}

    def create_pairing(self, token):
        """Agent grants a short-lived single-use device pairing capability."""
        code = new_pairing_code()
        with self.transaction() as db:
            scope = self._scope(db, token, "agent")
            sid = scope["id"]
            require(db.execute("SELECT 1 FROM bridge_bound_device WHERE session=?",(sid,)).fetchone() is None,
                    "device already paired; create a fresh session")
            require(db.execute("SELECT 1 FROM bridge_feedback WHERE session=?",(sid,)).fetchone() is None,
                    "session already used; create a fresh session")
            expires = min(scope["expires"], int(time.time()) + 300)
            db.execute("DELETE FROM bridge_pairing WHERE session=?", (sid,))
            db.execute("INSERT INTO bridge_pairing VALUES(?,?,?)",
                       (digest(code.encode()), sid, expires))
            return {"code":code[:4]+"-"+code[4:],"expires":expires,"session":sid}

    def redeem_pairing(self, code, build, project):
        code = normalize_pairing_code(code)
        require(code is not None and hex_id(build,40) and hex_id(project,64),"pairing refused")
        token = secrets.token_hex(32)
        with self.transaction() as db:
            row = db.execute("""SELECT s.*, p.expires AS pairing_expires FROM bridge_pairing p
                JOIN bridge_sessions s ON s.id=p.session WHERE p.hash=?""",
                (digest(code.encode()),)).fetchone()
            now = int(time.time())
            require(row is not None and not row["revoked"] and row["expires"]>now
                    and row["pairing_expires"]>now and row["build"]==build
                    and row["project"]==project,"pairing refused")
            sid=row["id"]
            require(db.execute("SELECT 1 FROM bridge_bound_device WHERE session=?",(sid,)).fetchone() is None,
                    "pairing refused")
            require(db.execute("SELECT 1 FROM bridge_feedback WHERE session=?",(sid,)).fetchone() is None,
                    "pairing refused")
            db.execute("INSERT INTO bridge_bound_device VALUES(?)",(sid,))
            # Exactly one current device credential per development session.
            db.execute("DELETE FROM bridge_tokens WHERE session=? AND role='device'",(sid,))
            db.execute("INSERT INTO bridge_tokens VALUES(?,?,?)",(digest(token.encode()),sid,"device"))
            db.execute("DELETE FROM bridge_pairing WHERE session=?",(sid,))
            return {"session":sid,"device_token":token,"expires":row["expires"],
                    "build":build,"project":project}

    def revoke(self, sid):
        with self.transaction() as db:
            db.execute("UPDATE bridge_sessions SET revoked=1 WHERE id=?", (sid,))

    def purge_expired(self):
        """Operator-only deletion. Expiry never extends from activity."""
        with self.transaction() as db:
            ids = [r[0] for r in db.execute(
                "SELECT id FROM bridge_sessions WHERE revoked=1 OR expires<=?",(int(time.time()),))]
            for sid in ids:
                for table in ("bridge_modules","bridge_relaunch","bridge_project_patches","bridge_patches","bridge_feedback","bridge_tokens","bridge_pairing","bridge_bound_device"):
                    db.execute("DELETE FROM "+table+" WHERE session=?",(sid,))
                db.execute("DELETE FROM bridge_sessions WHERE id=?",(sid,))
            return len(ids)

    def _check_bytes(self, db, sid, extra):
        for session,limit in ((sid,MAX_SESSION_BYTES),(None,MAX_TOTAL_BYTES)):
            where,args = (" WHERE session=?",(session,)) if session else ("",())
            feedback = db.execute("SELECT COALESCE(SUM(length(original)+length(marked)+length(CAST(task AS BLOB))),0) FROM bridge_feedback"+where,args).fetchone()[0]
            patches = db.execute("SELECT COALESCE(SUM(length(payload)+length(envelope)+length(CAST(receipt AS BLOB))),0) FROM bridge_patches"+where,args).fetchone()[0]
            relaunch = db.execute("SELECT COALESCE(SUM(length(bundle)+length(CAST(report AS BLOB))),0) FROM bridge_relaunch"+where,args).fetchone()[0]
            modules = db.execute("SELECT COALESCE(SUM(length(bytes)),0) FROM bridge_modules"+where,args).fetchone()[0]
            require(feedback+patches+relaunch+modules+extra<=limit,"mailbox storage quota reached")

    def _scope(self, db, token, role=None):
        require(hex_id(token, 64), "unauthorized")
        row = db.execute("""SELECT s.*, t.role FROM bridge_tokens t
            JOIN bridge_sessions s ON s.id=t.session WHERE t.hash=?""", (digest(token.encode()),)).fetchone()
        require(row is not None and not row["revoked"] and row["expires"] > int(time.time())
                and (role is None or row["role"] == role), "unauthorized")
        return row

    def identity(self, token):
        with self.transaction() as db:
            r = self._scope(db, token)
            return {k:r[k] for k in ("id","build","project","expires","role")}

    def submit_feedback(self, token, feedback_id, epoch, serial, tick, revision, task, original, marked):
        require(hex_id(feedback_id,32) and all(number(v) for v in (epoch,serial,tick,revision))
                and epoch > 0 and serial > 0, "invalid frame identity")
        require(isinstance(task,str) and 0 < len(task.encode("utf-8")) <= MAX_CONTEXT, "invalid task")
        clean, annotated = png(original), png(marked)
        require(clean[16:24]==annotated[16:24],"image dimensions differ")
        meta = json.dumps([epoch,serial,tick,revision,task,digest(clean),digest(annotated)],
                          ensure_ascii=False,separators=(",",":"))
        fingerprint = digest(meta.encode())
        with self.transaction() as db:
            sid = self._scope(db,token,"device")["id"]
            prior = db.execute("SELECT content_hash FROM bridge_feedback WHERE session=? AND id=?",
                               (sid,feedback_id)).fetchone()
            if prior:
                require(prior[0] == fingerprint, "feedback ID conflict")
                return {"feedback_id":feedback_id,"duplicate":True}
            require(db.execute("SELECT COUNT(*) FROM bridge_feedback WHERE session=?",(sid,)).fetchone()[0]
                    < MAX_FEEDBACK, "feedback capacity reached")
            self._check_bytes(db,sid,len(clean)+len(annotated)+len(task.encode("utf-8")))
            db.execute("INSERT INTO bridge_feedback VALUES(?,?,?,?,?,?,?,?,?,?,?)",
                       (sid,feedback_id,epoch,serial,tick,revision,task,clean,annotated,fingerprint,int(time.time())))
            return {"feedback_id":feedback_id,"duplicate":False}

    def list_feedback(self, token):
        with self.transaction() as db:
            sid = self._scope(db,token,"agent")["id"]
            rows = db.execute("""SELECT id,epoch,serial,tick,revision,created FROM bridge_feedback
                WHERE session=? ORDER BY created,id""",(sid,))
            return [dict(row) for row in rows]

    def feedback_after(self, token, after=0):
        """Feedback created after a cursor (unix seconds), oldest first: the wake-up/long-poll read model."""
        require(number(after) and after>=0,"invalid cursor")
        with self.transaction() as db:
            sid = self._scope(db,token,"agent")["id"]
            rows = db.execute("""SELECT id,epoch,serial,tick,revision,created FROM bridge_feedback
                WHERE session=? AND created>? ORDER BY created,id""",(sid,after))
            return [dict(row) for row in rows]

    def get_feedback(self, token, feedback_id, image=None):
        require(image in (None,"original","marked"),"invalid image selector")
        with self.transaction() as db:
            sid = self._scope(db,token,"agent")["id"]
            col = image or "id,epoch,serial,tick,revision,task,created"
            row = db.execute("SELECT "+col+" FROM bridge_feedback WHERE session=? AND id=?",
                             (sid,feedback_id)).fetchone()
            require(row is not None,"feedback not found")
            return row[0] if image else dict(row)

    def propose_patch(self, token, feedback_id, patch_id, kind, target, payload, options=None, note=""):
        require(hex_id(patch_id,32) and kind in PATCH_KINDS and target_id(target),"unsupported patch")
        # Optional short agent reply shown inline in MARKUP. Display text only: it is not part of
        # the authenticated envelope and the device never interprets it.
        require(isinstance(note,str) and len(note.encode("utf-8"))<=MAX_NOTE and
                not any(ord(ch)<32 and ch not in "\n\t" for ch in note),"invalid note")
        chosen = ",".join(patch_options(options, kind))
        data = decode(payload,MAX_PATCH)
        with self.transaction() as db:
            scope = self._scope(db,token,"agent")
            sid = scope["id"]
            fb = db.execute("SELECT epoch,tick,revision FROM bridge_feedback WHERE session=? AND id=?",
                            (sid,feedback_id)).fetchone()
            require(fb is not None,"feedback not found")
            envelope = {"scope":{"buildSha":scope["build"],"projectHash":scope["project"],
                                 "sessionId":sid,"runtimeEpoch":fb["epoch"]},
                        "patchId":patch_id,"payloadSha256":digest(data),"baseRevision":fb["revision"],
                        "tick":fb["tick"],"kind":kind,"target":target}
            encoded = json.dumps(envelope,sort_keys=True,separators=(",",":"))
            prior = db.execute("SELECT envelope,feedback,status,options FROM bridge_patches WHERE session=? AND id=?",
                               (sid,patch_id)).fetchone()
            if prior:
                require(prior["envelope"]==encoded and prior["feedback"]==feedback_id
                        and prior["options"]==chosen,"patch ID conflict")
                return {"patch_id":patch_id,"status":prior["status"]}
            require(db.execute("SELECT COUNT(*) FROM bridge_patches WHERE session=?",(sid,)).fetchone()[0]
                    < MAX_PATCHES,"patch capacity reached")
            self._check_bytes(db,sid,len(data)+len(encoded))
            db.execute("""INSERT INTO bridge_patches(session,id,feedback,envelope,payload,created,options,note)
                       VALUES(?,?,?,?,?,?,?,?)""",(sid,patch_id,feedback_id,encoded,data,int(time.time()),chosen,note))
            result = {"patch_id":patch_id,"status":"queued"}
            if chosen:
                result["options"] = chosen.split(",")
            return result

    def list_patches(self, token):
        with self.transaction() as db:
            sid = self._scope(db,token)["id"]
            return [dict(r) for r in db.execute("""SELECT id,feedback,created,status,receipt,choice AS option,origin,note
                FROM bridge_patches WHERE session=? ORDER BY created,id""",(sid,))]

    def get_patch(self, token, patch_id):
        with self.transaction() as db:
            scope = self._scope(db,token,"device")
            sid = scope["id"]
            row = db.execute("SELECT envelope,payload,status,feedback,options,note FROM bridge_patches WHERE session=? AND id=?",
                             (sid,patch_id)).fetchone()
            require(row is not None and row["status"]=="queued","patch not queued")
            envelope=json.loads(row["envelope"])
            options=row["options"].split(",") if row["options"] else []
            expires=min(scope["expires"],int(time.time())+120)
            mac=hmac.new(token.encode("ascii"),proposal_auth_message(row["feedback"],envelope,expires,options),hashlib.sha256).hexdigest()
            return {"feedback_id":row["feedback"],"envelope":envelope,"payload":encode(row["payload"]),
                    "expires":expires,"mac":mac,"status":"proposal_only","requires_local_approval":True,
                    "options":options,"note":row["note"]}

    # ---- livepatch-web-code (4.2.0): WebAssembly side modules for web Debug builds. Packets still name only a hash;
    # the agent uploads the module it built with the same emsdk, the device fetches the bytes of exactly the hash its
    # queued code:<id> proposal names and checks the hash itself before the loader sees them.
    def upload_module(self, token, module_id, wasm):
        require(isinstance(module_id, str) and MODULE_ID.fullmatch(module_id), "invalid module id")
        data = decode(wasm, MAX_MODULE)
        require(wasm_side_module(data), "not a WebAssembly side module (build it with -sSIDE_MODULE=1)")
        sha = digest(data)
        with self.transaction() as db:
            sid = self._scope(db, token, "agent")["id"]
            prior = db.execute("SELECT module FROM bridge_modules WHERE session=? AND sha=?", (sid, sha)).fetchone()
            if prior:
                require(prior["module"] == module_id, "module hash conflict")
                return {"module": module_id, "sha256": sha, "bytes": len(data), "duplicate": True}
            self._check_bytes(db, sid, len(data))
            db.execute("INSERT INTO bridge_modules VALUES(?,?,?,?,?)", (sid, sha, module_id, data, int(time.time())))
            return {"module": module_id, "sha256": sha, "bytes": len(data), "duplicate": False,
                    "payload": {"code": sha}, "target": "code:" + module_id}

    def get_module(self, token, patch_id, sha256):
        require(hex_id(patch_id, 32) and hex_id(sha256, 64), "invalid module request")
        with self.transaction() as db:
            sid = self._scope(db, token, "device")["id"]
            row = db.execute("SELECT envelope,payload,status FROM bridge_patches WHERE session=? AND id=?",
                             (sid, patch_id)).fetchone()
            require(row is not None and row["status"] == "queued", "patch not queued")
            envelope = json.loads(row["envelope"])
            target = envelope.get("target", "")
            require(envelope.get("kind") == "Logic" and target.startswith("code:"), "not a code: proposal")
            try:
                code = json.loads(bytes(row["payload"]).decode("utf-8")).get("code")
            except (ValueError, AttributeError):
                code = None
            require(code == sha256, "the proposal names another module version")
            mod = db.execute("SELECT module,bytes FROM bridge_modules WHERE session=? AND sha=?",
                             (sid, sha256)).fetchone()
            require(mod is not None and "code:" + mod["module"] == target, "module not uploaded")
            return {"patch_id": patch_id, "sha256": sha256, "module": encode(bytes(mod["bytes"]))}

    def report_patch(self, token, patch_id, status, receipt, option=""):
        """Terminal device receipt. Stage 36: with owner options the receipt names the chosen option:
        "preview" (accepted/rejected/rolled_back/failed: the preview is never persisted) or "relaunch"
        (status relaunch, after the relaunch bundle was uploaded)."""
        require(status in ("accepted","rejected","rolled_back","failed","relaunch") and isinstance(receipt,str)
                and len(receipt.encode("utf-8"))<=8192 and option in ("",)+PATCH_OPTIONS,"invalid receipt")
        require((status=="relaunch")==(option=="relaunch"),"relaunch receipt requires the relaunch option")
        with self.transaction() as db:
            sid = self._scope(db,token,"device")["id"]
            row = db.execute("SELECT status,receipt,options,choice FROM bridge_patches WHERE session=? AND id=?",
                             (sid,patch_id)).fetchone()
            require(row is not None,"patch not found")
            offered = row["options"].split(",") if row["options"] else []
            require(option=="" or option in offered,"option was not offered")
            require(not offered or option or status=="rejected","receipt must name the chosen option")
            if row["status"]!="queued":
                require(row["status"]==status and row["receipt"]==receipt and row["choice"]==option,
                        "terminal receipt conflict")
            else:
                if status=="relaunch":
                    require(db.execute("SELECT 1 FROM bridge_relaunch WHERE session=? AND patch=?",
                                       (sid,patch_id)).fetchone() is not None,"relaunch bundle not uploaded")
                self._check_bytes(db,sid,len(receipt.encode("utf-8")))
                db.execute("UPDATE bridge_patches SET status=?,receipt=?,choice=? WHERE session=? AND id=?",
                           (status,receipt,option,sid,patch_id))
            result = {"patch_id":patch_id,"status":status,"source":"device_reported"}
            if option:
                result["option"] = option
            return result

    def record_local_patch(self, token, feedback_id, patch_id, kind, target, payload, status, receipt):
        """Device records a patch the developer authored locally in MARKUP (no agent proposal) and its terminal
        result, so it joins the same history and carry-over as agent proposals (origin "local")."""
        require(hex_id(patch_id,32) and kind in PATCH_KINDS and target_id(target),"unsupported patch")
        require(status in ("accepted","rolled_back","failed") and isinstance(receipt,str)
                and len(receipt.encode("utf-8"))<=8192,"invalid receipt")
        data = decode(payload,MAX_PATCH)
        with self.transaction() as db:
            scope = self._scope(db,token,"device")
            sid = scope["id"]
            fb = db.execute("SELECT epoch,tick,revision FROM bridge_feedback WHERE session=? AND id=?",
                            (sid,feedback_id)).fetchone()
            require(fb is not None,"feedback not found")
            envelope = {"scope":{"buildSha":scope["build"],"projectHash":scope["project"],
                                 "sessionId":sid,"runtimeEpoch":fb["epoch"]},
                        "patchId":patch_id,"payloadSha256":digest(data),"baseRevision":fb["revision"],
                        "tick":fb["tick"],"kind":kind,"target":target}
            encoded = json.dumps(envelope,sort_keys=True,separators=(",",":"))
            prior = db.execute("SELECT envelope,feedback,status,receipt,origin FROM bridge_patches WHERE session=? AND id=?",
                               (sid,patch_id)).fetchone()
            if prior:
                require(prior["origin"]=="local" and prior["envelope"]==encoded and prior["feedback"]==feedback_id
                        and prior["status"]==status and prior["receipt"]==receipt,"patch ID conflict")
                return {"patch_id":patch_id,"status":status,"origin":"local","duplicate":True}
            require(db.execute("SELECT COUNT(*) FROM bridge_patches WHERE session=?",(sid,)).fetchone()[0]
                    < MAX_PATCHES,"patch capacity reached")
            self._check_bytes(db,sid,len(data)+len(encoded)+len(receipt.encode("utf-8")))
            db.execute("""INSERT INTO bridge_patches(session,id,feedback,envelope,payload,created,status,receipt,origin)
                       VALUES(?,?,?,?,?,?,?,?,'local')""",
                       (sid,patch_id,feedback_id,encoded,data,int(time.time()),status,receipt))
            return {"patch_id":patch_id,"status":status,"origin":"local","duplicate":False}

    def patch_state(self, token, patch_id):
        """One patch as MARKUP shows it (agent or device of the session): origin, result, the offered options and
        the choice, carry-over (none / proposed / applied / carried_over in a build / refused) and, for Logic,
        how the edit takes effect (pending / live_data / live_module vN / preview_only / hot_relaunch_required /
        relaunched with parity / next_build_only / failed or rolled_back with the previous state kept)."""
        with self.transaction() as db:
            sid = self._scope(db,token)["id"]
            row = db.execute("""SELECT p.id,p.feedback,p.envelope,p.payload,p.status,p.receipt,p.options,p.choice,
                p.origin,p.created,pp.status AS project_status,pp.manifest,pp.commit_sha,pp.build,pp.parity AS twin_parity,
                r.status AS relaunch_status,r.build AS relaunch_build,r.report AS relaunch_report,r.tick AS relaunch_tick
                FROM bridge_patches p
                LEFT JOIN bridge_project_patches pp ON pp.session=p.session AND pp.patch=p.id
                LEFT JOIN bridge_relaunch r ON r.session=p.session AND r.patch=p.id
                WHERE p.session=? AND p.id=?""",(sid,patch_id)).fetchone()
            require(row is not None,"patch not found")
            envelope = json.loads(row["envelope"])
            kind, target = envelope["kind"], envelope["target"]
            out = {"patch_id":patch_id,"feedback_id":row["feedback"],"origin":row["origin"],"kind":kind,
                   "target":target,"tick":envelope["tick"],"status":row["status"],"receipt":row["receipt"],
                   "options":row["options"].split(",") if row["options"] else [],"option":row["choice"]}
            carry = {"state":"none"}
            if row["project_status"]:
                carry = {"state":row["project_status"],"files":[f["path"] for f in json.loads(row["manifest"])],
                         "commit":row["commit_sha"],"build":row["build"]}
            out["carry_over"] = carry
            report = json.loads(row["relaunch_report"]) if row["relaunch_report"] else None
            if row["relaunch_status"]:
                out["relaunch"] = {"status":row["relaunch_status"],"tick":row["relaunch_tick"],
                                   "build":row["relaunch_build"],"parity":report}
            if kind == "Logic":
                out["logic"] = self._logic_state(db, sid, row, target, carry, report)
            return out

    @staticmethod
    def _logic_state(db, sid, row, target, carry, report):
        status, option = row["status"], row["choice"]
        state = {"queued":"pending","rejected":"rejected","rolled_back":"rolled_back","failed":"failed"}.get(status)
        result = {}
        if state in ("rolled_back","failed"):
            result["previous_kept"] = True
        elif status == "relaunch":
            state = "relaunched" if row["relaunch_status"] == "restored" else "hot_relaunch_required"
            if report is not None:
                result["parity"] = report
        elif status == "accepted" and option == "preview":
            state = "preview_only"
        elif status == "accepted" and target.startswith("code:"):
            try:
                code = json.loads(bytes(row["payload"]).decode("utf-8")).get("code","")
            except (ValueError, UnicodeError, AttributeError):
                code = ""
            if code == "static":
                state = "live_module_static"
            else:
                # vN: the Nth accepted hot-swapped version of this module in the session.
                earlier = 0
                for other in db.execute("""SELECT payload,envelope FROM bridge_patches WHERE session=? AND status='accepted'
                                           AND created<=? AND id<>?""",(sid,row["created"],row["id"])):
                    try:
                        if json.loads(other["envelope"])["target"] == target and \
                                json.loads(bytes(other["payload"]).decode("utf-8")).get("code") not in (None,"static"):
                            earlier += 1
                    except (ValueError, UnicodeError, AttributeError, KeyError):
                        pass
                state = "live_module"
                result["version"] = earlier + 1
                result["code"] = code
        elif status == "accepted" and lua_twin_module(target):
            if twin_payload(row["payload"]) is None:
                state = "live_twin_static"
            else:
                # Stage 45: the twin runs now; the C++ port is owed until a build proves parity.
                state = "live_twin"
                result["cpp_port"] = {"none":"required","proposed":"recorded","applied":"committed",
                                      "carried_over":"in_build","refused":"refused"}.get(carry["state"],"required")
                if row["twin_parity"]:
                    result["twin_parity"] = json.loads(row["twin_parity"])
        elif status == "accepted":
            state = "live_data"
        result["state"] = state
        # The C++ form takes effect from a build: say when that is the only way the edit lands.
        if state in ("preview_only","rejected","pending") and carry["state"] != "none":
            result["next_build_only"] = True
        if carry["state"] == "carried_over":
            result["in_build"] = carry["build"]
        return result

    # ---- Stage 36: hot relaunch (devices that never load code). The device uploads a relaunch bundle at the
    # proposal's tick; the agent fetches it, carries the C++ project patch over, builds and redeploys; the rebuilt
    # build restores the bundle and the agent records its parity report.
    def submit_relaunch(self, token, patch_id, bundle):
        data = decode(bundle, MAX_RELAUNCH)
        header = parse_relaunch(data)
        with self.transaction() as db:
            scope = self._scope(db,token,"device")
            sid = scope["id"]
            row = db.execute("SELECT envelope,status,options FROM bridge_patches WHERE session=? AND id=?",
                             (sid,patch_id)).fetchone()
            require(row is not None and "relaunch" in row["options"].split(","),"relaunch not offered")
            require(row["status"] in ("queued","relaunch"),"patch already resolved")
            envelope = json.loads(row["envelope"])
            require(header["patchId"]==patch_id and header["buildSha"]==scope["build"]
                    and header["projectHash"]==scope["project"] and header["tick"]==envelope["tick"],
                    "relaunch bundle does not match the proposal")
            sha = digest(data)
            prior = db.execute("SELECT sha FROM bridge_relaunch WHERE session=? AND patch=?",(sid,patch_id)).fetchone()
            if prior:
                require(prior["sha"]==sha,"relaunch bundle conflict")
                return {"patch_id":patch_id,"sha256":sha,"duplicate":True}
            self._check_bytes(db,sid,len(data))
            db.execute("""INSERT INTO bridge_relaunch(session,patch,tick,bundle,sha,created)
                       VALUES(?,?,?,?,?,?)""",(sid,patch_id,header["tick"],data,sha,int(time.time())))
            return {"patch_id":patch_id,"sha256":sha,"duplicate":False}

    def get_relaunch(self, token, patch_id, bundle=False):
        with self.transaction() as db:
            sid = self._scope(db,token,"agent")["id"]
            row = db.execute("""SELECT tick,bundle,sha,status,build,report FROM bridge_relaunch
                             WHERE session=? AND patch=?""",(sid,patch_id)).fetchone()
            require(row is not None,"relaunch bundle not found")
            header = parse_relaunch(bytes(row["bundle"]))
            out = {"patch_id":patch_id,"tick":row["tick"],"sha256":row["sha"],"status":row["status"],
                   "build":row["build"],"from_build":header["buildSha"],"bytes":len(row["bundle"]),
                   "preview":header["preview"] is not None,
                   "report":json.loads(row["report"]) if row["report"] else None}
            if bundle:
                out["bundle_base64"] = encode(bytes(row["bundle"]))
            return out

    def mark_relaunch(self, token, patch_id, status, build="", report=None):
        """built = the carried-over commit was built and deployed (build id); restored = the rebuilt build
        restored the bundle at the same tick and produced its parity report (JSON object from the device)."""
        require(status in ("built","restored") and target_id(build),"invalid relaunch status")
        text = ""
        if status=="restored":
            require(isinstance(report,dict) and isinstance(report.get("restored"),bool),"parity report required")
            text = json.dumps(report,sort_keys=True,separators=(",",":"))
            require(len(text.encode("utf-8"))<=MAX_PARITY_REPORT,"parity report too large")
        order = {"uploaded":0,"built":1,"restored":2}
        with self.transaction() as db:
            sid = self._scope(db,token,"agent")["id"]
            row = db.execute("SELECT status,build,report FROM bridge_relaunch WHERE session=? AND patch=?",
                             (sid,patch_id)).fetchone()
            require(row is not None,"relaunch bundle not found")
            if row["status"]==status:
                require(row["build"]==build and (status!="restored" or row["report"]==text),"relaunch conflict")
                return {"patch_id":patch_id,"status":status}
            require(order[status]==order[row["status"]]+1,"invalid relaunch transition")
            require(status!="restored" or row["build"]==build,"restored build must be the built one")
            db.execute("UPDATE bridge_relaunch SET status=?,build=?,report=? WHERE session=? AND patch=?",
                       (status,build,text,sid,patch_id))
            return {"patch_id":patch_id,"status":status}

    # ---- carry-over: accepted live patch -> project patch -> applied commit/build.
    # Same store and session; the running build is never the source of truth.
    def record_project_patch(self, token, patch_id, files, diff):
        """Agent records the source change for an ACCEPTED live patch.

        files: [{"path": repo-relative, "sha256": hex64, "bytes": int}], diff: base64 unified diff.
        Rolled-back/rejected/failed patches never get a project patch. Gameplay Lua is refused
        as a final form (Lua only under ui/); gameplay logic is C++ under native/.
        """
        require(isinstance(files,list) and 0 < len(files) <= MAX_PROJECT_FILES,"invalid project patch files")
        paths=[]
        for f in files:
            require(isinstance(f,dict) and set(f)=={"path","sha256","bytes"} and hex_id(f["sha256"],64)
                    and number(f["bytes"]) and f["bytes"]<=MAX_PATCH,"invalid project patch file")
            path=f["path"]
            require(project_path(path),"invalid project path")
            require(not path.endswith(".lua") or path.startswith("ui/") or twin_with_cpp(path,files),
                    "gameplay Lua is not a valid final form; port it to a C++ native module")
            require(not path.endswith((".dll",".dylib",".so",".exe",".a",".o")),"binaries are not project patches")
            paths.append(path)
        require(len(set(paths))==len(paths),"duplicate project path")
        data=decode(diff,MAX_PATCH)
        manifest=json.dumps(sorted(files,key=lambda f:f["path"]),sort_keys=True,separators=(",",":"))
        with self.transaction() as db:
            sid=self._scope(db,token,"agent")["id"]
            row=db.execute("SELECT status,envelope,payload FROM bridge_patches WHERE session=? AND id=?",
                           (sid,patch_id)).fetchone()
            require(row is not None,"patch not found")
            require(row["status"] in ("accepted","relaunch"),
                    "only an accepted (or relaunch-chosen) live patch yields a project patch")
            self._require_twin_port(row,files)
            prior=db.execute("SELECT manifest,diff,status FROM bridge_project_patches WHERE session=? AND patch=?",
                             (sid,patch_id)).fetchone()
            if prior:
                require(prior["manifest"]==manifest and bytes(prior["diff"])==data,"project patch conflict")
                return {"patch_id":patch_id,"status":prior["status"]}
            self._check_bytes(db,sid,len(data)+len(manifest))
            db.execute("""INSERT INTO bridge_project_patches(session,patch,manifest,diff,created)
                       VALUES(?,?,?,?,?)""",(sid,patch_id,manifest,data,int(time.time())))
            return {"patch_id":patch_id,"status":"proposed"}

    @staticmethod
    def _require_twin_port(row, files):
        """Stage 45: the project patch of an accepted lua:<id> edit is its C++ port. It must carry the exact twin
        the owner accepted (same bytes) next to that module's C++ change, so the C++ is the source again."""
        module = lua_twin_module(json.loads(row["envelope"]).get("target"))
        twin = twin_payload(row["payload"]) if module else None
        if twin is None:
            return
        digest = hashlib.sha256(twin).hexdigest()
        names = [f["path"] for f in files if f["path"].split("/")[0] == "native"
                 and f["path"].split("/")[-1] == module + ".twin.lua"]
        require(names, f"port the accepted lua:{module} edit to C++: record native/<module>/{module}.twin.lua "
                       "with the accepted bytes together with the module's C++ change")
        ok = [f for f in files if f["path"] in names and f["sha256"] == digest and f["bytes"] == len(twin)]
        require(ok, f"native/.../{module}.twin.lua differs from the twin accepted on the device; "
                    "carry the accepted source and make the same change in C++")
        require(twin_with_cpp(ok[0]["path"], files), f"lua:{module}: the C++ port of the twin edit is missing "
                "(change the module's .cpp/.h in the same folder)")

    def mark_project_patch(self, token, patch_id, status, commit_sha="", build="", parity=None):
        """applied = committed to the project branch; carried_over = the next build/test of
        that commit passed (commit and build id required); refused = developer declined.
        For an accepted lua:<id> twin edit, carried_over also needs the --lua-twin-parity report of that build
        proving the ported C++ equals the twin every tick (Stage 45)."""
        require(status in ("applied","carried_over","refused"),"invalid project patch status")
        require(status=="refused" or hex_id(commit_sha,40),"commit SHA required")
        require(status!="carried_over" or target_id(build),"build id required")
        order={"proposed":0,"applied":1,"carried_over":2,"refused":2}
        with self.transaction() as db:
            sid=self._scope(db,token,"agent")["id"]
            row=db.execute("""SELECT pp.status,pp.commit_sha,p.envelope,p.payload FROM bridge_project_patches pp
                JOIN bridge_patches p ON p.session=pp.session AND p.id=pp.patch
                WHERE pp.session=? AND pp.patch=?""",(sid,patch_id)).fetchone()
            require(row is not None,"project patch not found")
            if row["status"]==status:
                return {"patch_id":patch_id,"status":status}
            require(order[status]>order[row["status"]] and row["status"] not in ("refused","carried_over"),
                    "invalid project patch transition")
            require(status!="carried_over" or row["commit_sha"]==commit_sha,"carried-over build must use the applied commit")
            module = lua_twin_module(json.loads(row["envelope"]).get("target"))
            stored = ""
            if status=="carried_over" and module and twin_payload(row["payload"]) is not None:
                require(twin_parity_ok(parity,module),
                        f"lua:{module}: carried_over needs a passing aiverse_headless --lua-twin-parity report of this "
                        f"build (ok, >= {MIN_TWIN_PARITY_TICKS} ticks, {module} twinned, no divergence)")
                stored = json.dumps({k:parity[k] for k in ("ok","ticks","twinned","seed") if k in parity},
                                    sort_keys=True,separators=(",",":"))
                require(len(stored)<=MAX_PARITY_REPORT,"parity report too large")
            db.execute("UPDATE bridge_project_patches SET status=?,commit_sha=?,build=?,parity=? WHERE session=? AND patch=?",
                       (status,commit_sha,build,stored,sid,patch_id))
            return {"patch_id":patch_id,"status":status}

    def get_project_patch(self, token, patch_id):
        """The recorded project patch (manifest + base64 unified diff) for tools/agent_bridge/carry_over.py."""
        with self.transaction() as db:
            sid=self._scope(db,token,"agent")["id"]
            row=db.execute("""SELECT manifest,diff,status,commit_sha,build FROM bridge_project_patches
                           WHERE session=? AND patch=?""",(sid,patch_id)).fetchone()
            require(row is not None,"project patch not found")
            return {"patch_id":patch_id,"status":row["status"],"files":json.loads(row["manifest"]),
                    "diff_base64":base64.b64encode(bytes(row["diff"])).decode(),
                    "commit":row["commit_sha"] or "","build":row["build"] or ""}

    def history(self, token, feedback_id):
        """markup -> live patches -> receipts -> project patches -> commit/build (one thread)."""
        with self.transaction() as db:
            sid=self._scope(db,token)["id"]
            require(db.execute("SELECT 1 FROM bridge_feedback WHERE session=? AND id=?",(sid,feedback_id)).fetchone()
                    is not None,"feedback not found")
            rows=db.execute("""SELECT p.id,p.created,p.status,p.receipt,p.options,p.choice,p.origin,pp.status AS project_status,
                pp.manifest,pp.commit_sha,pp.build,r.status AS relaunch_status,r.build AS relaunch_build,
                r.report AS relaunch_report,r.tick AS relaunch_tick FROM bridge_patches p
                LEFT JOIN bridge_project_patches pp ON pp.session=p.session AND pp.patch=p.id
                LEFT JOIN bridge_relaunch r ON r.session=p.session AND r.patch=p.id
                WHERE p.session=? AND p.feedback=? ORDER BY p.created,p.id""",(sid,feedback_id))
            out=[]
            for r in rows:
                item={"patch_id":r["id"],"created":r["created"],"status":r["status"],"receipt":r["receipt"],
                      "origin":r["origin"]}
                if r["options"]:
                    item["options"]=r["options"].split(",")
                    item["option"]=r["choice"]
                if r["relaunch_status"]:
                    item["relaunch"]={"status":r["relaunch_status"],"tick":r["relaunch_tick"],"build":r["relaunch_build"],
                                      "report":json.loads(r["relaunch_report"]) if r["relaunch_report"] else None}
                if r["project_status"]:
                    item["project_patch"]={"status":r["project_status"],"files":json.loads(r["manifest"]),
                                           "commit":r["commit_sha"],"build":r["build"]}
                out.append(item)
            return {"feedback_id":feedback_id,"patches":out}
