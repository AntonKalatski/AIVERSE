#!/usr/bin/env python3
"""Run the AIVERSE Agent Bridge on your own computer (macOS, Linux, Windows).

One command starts everything a MARKUP Debug build needs on the local network:
  * a private store (SQLite) in the bridge home folder (default ~/.aiverse/agent-bridge),
  * a local certificate authority and a server certificate for this computer's LAN address,
  * the TLS device gateway (pairing, feedback, proposals, receipts) with rate/body limits,
  * an MCP configuration for a local agent (stdio; the credential stays in a private file),
  * optionally a wake command that starts the agent when new feedback arrives.

    python3 tools/agent_bridge/run_bridge.py start --project "$PROJECT_ROOT"
    python3 tools/agent_bridge/run_bridge.py pair            # new pairing code (bridge running)
    python3 tools/agent_bridge/run_bridge.py build-args      # flags for aiversebuild --config Debug
    python3 tools/agent_bridge/run_bridge.py status

Nothing secret is printed except the short single-use pairing code, which is meant to be typed on
the device. See docs/agent-bridge.md "Run it on your computer".
"""
import argparse
import hashlib
import ipaddress
import json
import re
import os
import shlex
import shutil
import signal
import socket
import ssl
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from store import Store, BridgeError  # noqa: E402

DEFAULT_PORT = 8443
SESSION_TTL = 12 * 3600
MCP_NAME = "aiverse-bridge"
WAKE_PROMPT = ("New AIVERSE MARKUP feedback arrived through the Agent Bridge (feedback id in "
               "$AIVERSE_FEEDBACK_ID). Follow the aiverse-markup-bridge skill: read it with "
               "markup_get_feedback and markup_get_screenshot, then propose a bounded LivePatch "
               "correction with livepatch_propose (with a short note) or explain in the note why none "
               "is possible. Never apply or accept anything yourself.")


def default_home():
    env = os.environ.get("AIVERSE_BRIDGE_HOME")
    return Path(env).expanduser() if env else Path.home() / ".aiverse" / "agent-bridge"


def private_write(path, text):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(str(path), os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write(text)
    try:
        os.chmod(path, 0o600)
    except OSError:
        pass


def lan_address():
    """The address of the interface that routes to the LAN (no packet is sent)."""
    for probe in ("10.255.255.255", "192.168.255.255", "8.8.8.8"):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            s.connect((probe, 1))
            ip = s.getsockname()[0]
            if ip and not ip.startswith("127.") and ip != "0.0.0.0":
                return ip
        except OSError:
            pass
        finally:
            s.close()
    return None


# ------------------------------------------------------------------ certificates

def _openssl():
    exe = shutil.which("openssl")
    if not exe:
        raise SystemExit("openssl not found. macOS and Linux include it; on Windows install Git for Windows "
                         "(it ships openssl) or run: python -m pip install cryptography")
    return exe


def _run_openssl(args):
    r = subprocess.run([_openssl()] + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if r.returncode != 0:
        raise SystemExit("openssl failed: " + (r.stderr.strip().splitlines() or ["?"])[-1])
    return r.stdout


def _crypto_available():
    try:
        import cryptography  # noqa: F401
        return True
    except ImportError:
        return False


def make_ca(home):
    """Local certificate authority for this computer's bridge (key never leaves the home folder)."""
    key, cert = home / "ca.key", home / "ca.pem"
    if key.exists() and cert.exists():
        return cert
    if _crypto_available():
        _crypto_ca(key, cert)
    else:
        with tempfile.TemporaryDirectory() as t:
            cnf = Path(t) / "ca.cnf"
            cnf.write_text("[req]\ndistinguished_name=dn\nprompt=no\nx509_extensions=v3\n"
                           "[dn]\nCN=AIVERSE Agent Bridge local CA\nO=AIVERSE development (this computer only)\n"
                           "[v3]\nbasicConstraints=critical,CA:TRUE,pathlen:0\nkeyUsage=critical,keyCertSign,cRLSign\n"
                           "subjectKeyIdentifier=hash\n")
            _run_openssl(["ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", str(key)])
            os.chmod(key, 0o600)
            _run_openssl(["req", "-new", "-x509", "-sha256", "-days", "1825", "-key", str(key),
                          "-config", str(cnf), "-out", str(cert)])
    return cert


def make_server_cert(home, host):
    """Server certificate for the current LAN address, re-issued when the address changes."""
    key, cert, meta = home / "server.key", home / "server.pem", home / "server.json"
    try:
        if json.loads(meta.read_text()).get("host") == host and cert.exists() and key.exists():
            return cert, key
    except (OSError, ValueError):
        pass
    san_ip = [host, "127.0.0.1"]
    if _crypto_available():
        _crypto_server(home, key, cert, host, san_ip)
    else:
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            (t / "req.cnf").write_text("[req]\ndistinguished_name=dn\nprompt=no\n[dn]\nCN=" + host + "\n")
            san = ",".join(["IP:" + ip for ip in san_ip] + ["DNS:localhost"])
            (t / "ext.cnf").write_text("[v3]\nbasicConstraints=critical,CA:FALSE\n"
                                       "keyUsage=critical,digitalSignature,keyEncipherment\n"
                                       "extendedKeyUsage=serverAuth\nsubjectAltName=" + san + "\n"
                                       "authorityKeyIdentifier=keyid\nsubjectKeyIdentifier=hash\n")
            _run_openssl(["ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", str(key)])
            os.chmod(key, 0o600)
            _run_openssl(["req", "-new", "-key", str(key), "-config", str(t / "req.cnf"), "-out", str(t / "s.csr")])
            serial = "0x" + os.urandom(16).hex()
            _run_openssl(["x509", "-req", "-sha256", "-days", "397", "-in", str(t / "s.csr"),
                          "-CA", str(home / "ca.pem"), "-CAkey", str(home / "ca.key"), "-set_serial", serial,
                          "-extfile", str(t / "ext.cnf"), "-extensions", "v3", "-out", str(cert)])
    private_write(meta, json.dumps({"host": host}))
    return cert, key


def _crypto_ca(key_path, cert_path):
    import datetime
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.x509.oid import NameOID
    key = ec.generate_private_key(ec.SECP256R1())
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "AIVERSE Agent Bridge local CA"),
                      x509.NameAttribute(NameOID.ORGANIZATION_NAME, "AIVERSE development (this computer only)")])
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(key.public_key())
            .serial_number(x509.random_serial_number()).not_valid_before(now - datetime.timedelta(minutes=5))
            .not_valid_after(now + datetime.timedelta(days=1825))
            .add_extension(x509.BasicConstraints(ca=True, path_length=0), critical=True)
            .add_extension(x509.KeyUsage(False, False, False, False, False, True, True, False, False), critical=True)
            .add_extension(x509.SubjectKeyIdentifier.from_public_key(key.public_key()), critical=False)
            .sign(key, hashes.SHA256()))
    private_write(key_path, key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                              serialization.NoEncryption()).decode())
    Path(cert_path).write_bytes(cert.public_bytes(serialization.Encoding.PEM))


def _crypto_server(home, key_path, cert_path, host, san_ip):
    import datetime
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID
    ca_key = serialization.load_pem_private_key((home / "ca.key").read_bytes(), None)
    ca = x509.load_pem_x509_certificate((home / "ca.pem").read_bytes())
    key = ec.generate_private_key(ec.SECP256R1())
    now = datetime.datetime.now(datetime.timezone.utc)
    san = [x509.IPAddress(ipaddress.ip_address(ip)) for ip in san_ip] + [x509.DNSName("localhost")]
    cert = (x509.CertificateBuilder().subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, host)]))
            .issuer_name(ca.subject).public_key(key.public_key()).serial_number(x509.random_serial_number())
            .not_valid_before(now - datetime.timedelta(minutes=5)).not_valid_after(now + datetime.timedelta(days=397))
            .add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
            .add_extension(x509.KeyUsage(True, False, True, False, False, False, False, False, False), critical=True)
            .add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), critical=False)
            .add_extension(x509.SubjectAlternativeName(san), critical=False)
            .add_extension(x509.AuthorityKeyIdentifier.from_issuer_public_key(ca_key.public_key()), critical=False)
            .sign(ca_key, hashes.SHA256()))
    private_write(key_path, key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                              serialization.NoEncryption()).decode())
    Path(cert_path).write_bytes(cert.public_bytes(serialization.Encoding.PEM))


def ca_fingerprint(home):
    der = ssl.PEM_cert_to_DER_cert((home / "ca.pem").read_text())
    h = hashlib.sha256(der).hexdigest().upper()
    return ":".join(h[i:i + 2] for i in range(0, len(h), 2))


# ------------------------------------------------------------------ identity

def engine_build(engine):
    try:
        out = subprocess.run(["git", "-C", str(engine), "rev-parse", "HEAD"], stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL, text=True, timeout=20).stdout.strip()
        if len(out) == 40:
            return out
    except (OSError, subprocess.TimeoutExpired):
        pass
    return None


def project_hash(project):
    """Stable nonsecret project identity: SHA-256 of the project's game.json bytes."""
    game = Path(project) / "game.json"
    if not game.is_file():
        raise SystemExit("not an AIVERSE project (no game.json): pass --project with the game folder")
    return hashlib.sha256(game.read_bytes()).hexdigest()


# ------------------------------------------------------------------ session state

def load_state(home):
    try:
        return json.loads((home / "state.json").read_text())
    except (OSError, ValueError):
        return {}


def save_state(home, state):
    private_write(home / "state.json", json.dumps(state, indent=1))


def new_session(home, store, build, project, ttl):
    s = store.create_session(build, project, ttl)
    private_write(home / "agent.token", s["agent_token"] + "\n")
    # The device credential from create_session is never used: the device gets its own at pairing.
    state = load_state(home)
    state.update({"session": s["session"], "expires": s["expires"], "build": build, "project": project})
    save_state(home, state)
    return s


def agent_token(home):
    return (home / "agent.token").read_text().strip()


def session_usable(home, store):
    try:
        ident = store.identity(agent_token(home))
        return ident["expires"] > time.time() + 600
    except (OSError, BridgeError):
        return False


def create_pairing(home, store, ttl):
    """A pairing code for the current session; a fresh session when the old one is paired/used/expired."""
    state = load_state(home)
    if not session_usable(home, store):
        new_session(home, store, state["build"], state["project"], ttl)
    try:
        return store.create_pairing(agent_token(home))
    except BridgeError:
        new_session(home, store, state["build"], state["project"], ttl)
        return store.create_pairing(agent_token(home))


def write_mcp_config(home, python):
    server = HERE / "server.py"
    cfg = {"mcpServers": {MCP_NAME: {"command": python, "args": [
        str(server), "--db", str(home / "bridge.db"), "serve", "--transport", "stdio",
        "--token-file", str(home / "agent.token")]}}}
    private_write(home / "mcp.json", json.dumps(cfg, indent=1))
    return home / "mcp.json"


def wake_command(kind, home, engine):
    if not kind:
        return None
    if kind == "claude":
        exe = shutil.which("claude")
        if not exe:
            print("WARNING: --wake claude: the 'claude' CLI is not on PATH; wake-up disabled.")
            return None
        return [exe, "-p", WAKE_PROMPT, "--mcp-config", str(home / "mcp.json"),
                "--allowedTools", "mcp__" + MCP_NAME]
    return shlex.split(kind)


def mcp_python(home):
    """Python with the pinned MCP SDK: the bridge venv if present, else this interpreter."""
    for cand in (home / "venv" / "bin" / "python", home / "venv" / "Scripts" / "python.exe"):
        if cand.exists():
            return str(cand)
    return sys.executable


def print_banner(origin, code, expires, fingerprint, home, port, mcp_ready):
    mins = max(1, int((expires - time.time()) // 60))
    line = "=" * 72
    print(line)
    print("AIVERSE Agent Bridge is running on this computer")
    print(line)
    print("Bridge address (built into the Debug APK, editable in MARKUP):  " + origin)
    print("")
    print("PAIRING CODE:  %s   (single use, valid %d min)" % (code, mins))
    print("On the device: open the Debug game, tap MARKUP, open 'Agent Bridge', type the code, tap Pair.")
    print("New code at any time:  run_bridge.py pair")
    print("")
    print("Before you pair, check:")
    print("  * the phone is on the SAME Wi-Fi / LAN as this computer (mobile data does not work;")
    print("    guest Wi-Fi and 'client/AP isolation' block it, so do VPNs and corporate firewalls);")
    print("  * this computer stays on and awake while you test (sleep stops the bridge);")
    print("  * TCP port %d is allowed by this computer's firewall (macOS asks once: Allow);" % port)
    print("  * certificate: Debug Android builds made with 'run_bridge.py build-args' trust this computer's")
    print("    local CA automatically (Debug only, never Release). Desktop Debug builds need the CA trusted")
    print("    once by the OS (see docs). CA SHA-256: " + fingerprint[:47] + "...")
    print("")
    print("Agent: MCP server '%s' (stdio). Config written to the bridge home: mcp.json" % MCP_NAME)
    if not mcp_ready:
        print("  NOTE: the MCP Python SDK is not installed for this interpreter; the start script installs it")
        print("  into the bridge venv (pip install -r tools/agent_bridge/requirements.txt).")
    print("Stop: Ctrl+C (or close this window). Data stays in the bridge home folder.")
    print(line, flush=True)


def cmd_start(args):
    home = Path(args.home).expanduser() if args.home else default_home()
    home.mkdir(parents=True, exist_ok=True)
    try:
        os.chmod(home, 0o700)
    except OSError:
        pass
    os.umask(0o077)
    host = args.host or lan_address()
    if not host:
        raise SystemExit("No LAN address found: connect this computer to the Wi-Fi/LAN the phone uses, or pass --host")
    try:
        ip = ipaddress.ip_address(host)
        if not ip.is_private:
            print("WARNING: %s is not a private LAN address. Do not expose the bridge to the internet." % host)
    except ValueError:
        pass
    engine = Path(args.engine).resolve() if args.engine else HERE.parent.parent
    build = args.build or engine_build(engine)
    if not build:
        raise SystemExit("Engine build id unknown (not a git checkout): pass --build <40-hex SHA used for the APK>")
    project = args.project_hash or (project_hash(args.project) if args.project else None)
    if not project:
        raise SystemExit("Pass --project <game folder> (or --project-hash) so the bridge matches the Debug build")
    make_ca(home)
    cert, key = make_server_cert(home, host)
    port = args.port
    origin = "https://%s:%d" % (host, port)
    store = Store(str(home / "bridge.db"))
    state = load_state(home)
    if state.get("build") != build or state.get("project") != project or not session_usable(home, store):
        state.update({"build": build, "project": project})
        save_state(home, state)
        new_session(home, store, build, project, args.ttl)
    state = load_state(home)
    state.update({"origin": origin, "host": host, "port": port, "ca": str(home / "ca.pem")})
    save_state(home, state)
    # build profile read by 'aiversebuild --markup' and by 'run_bridge.py build-args'
    private_write(home / "build.json", json.dumps({"origin": origin, "build": build, "project": project,
                                                   "ca": str(home / "ca.pem")}, indent=1))
    python = mcp_python(home)
    write_mcp_config(home, python)
    mcp_ready = subprocess.run([python, "-c", "import mcp"], stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL).returncode == 0

    import gateway
    from device_http import valid_web_origin
    for o in args.web_origin:
        if not valid_web_origin(o):
            raise SystemExit("--web-origin %r: an https://host[:port] origin without a path" % o)
    wake = wake_command(args.wake, home, engine)
    try:
        server = gateway.serve(args.bind or host, port, str(cert), str(key), str(home / "bridge.db"),
                               web_origins=args.web_origin, wake_argv=wake, home=str(home), verbose=True)
    except OSError as e:
        raise SystemExit("Cannot listen on port %d (%s). Another bridge running? Use --port." % (port, e.strerror))
    # A phone on USB reaches the bridge through `adb reverse` on this computer's loopback: listen there too
    # (same TLS certificate, which names 127.0.0.1; loopback is never reachable from the network).
    loopback = None
    if (args.bind or host) not in ("127.0.0.1", "0.0.0.0", "::", "localhost"):
        try:
            loopback = gateway.serve("127.0.0.1", port, str(cert), str(key), str(home / "bridge.db"),
                                     web_origins=args.web_origin, wake_argv=wake, home=str(home), verbose=True)
            import threading
            threading.Thread(target=loopback.serve_forever, kwargs={"poll_interval": 0.5}, daemon=True).start()
        except OSError:
            loopback = None   # loopback port taken: USB (adb reverse) needs --bind 0.0.0.0 then
    private_write(home / "bridge.pid", str(os.getpid()))
    grant = None if args.no_pair else create_pairing(home, store, args.ttl)
    if grant and args.code_file:
        private_write(args.code_file, grant["code"] + "\n")
    if not args.quiet:
        print_banner(origin, grant["code"] if grant else "(none: run_bridge.py pair)",
                     grant["expires"] if grant else time.time() + 60, ca_fingerprint(home), home, port, mcp_ready)
        if wake:
            print("Wake-up: on new feedback this computer runs: %s" % ("claude -p ... (MCP %s)" % MCP_NAME
                  if args.wake == "claude" else "the configured --wake command"), flush=True)
    else:
        print(json.dumps({"listening": True, "port": port, "paired_code_written": bool(grant and args.code_file)}),
              flush=True)

    def stop(*_):
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, stop)
    try:
        server.serve_forever(poll_interval=0.5)
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
        if loopback:
            loopback.shutdown()
            loopback.server_close()
        try:
            (home / "bridge.pid").unlink()
        except OSError:
            pass
        print("Bridge stopped.", flush=True)


def cmd_pair(args):
    home = Path(args.home).expanduser() if args.home else default_home()
    os.umask(0o077)
    store = Store(str(home / "bridge.db"))
    if not load_state(home).get("build"):
        raise SystemExit("Start the bridge first: run_bridge.py start --project <game folder>")
    grant = create_pairing(home, store, args.ttl)
    if args.android:
        push_android_code(args, grant["code"])
        print(json.dumps({"pushed_to": args.android, "expires": grant["expires"]}))
        return
    if args.code_file:
        private_write(args.code_file, grant["code"] + "\n")
        print(json.dumps({"code_written": True, "expires": grant["expires"]}))
    else:
        print("PAIRING CODE: %s  (single use, valid %d min)" % (grant["code"], (grant["expires"] - time.time()) // 60))


def push_android_code(args, code):
    """Hand a single-use code to an installed Debug app (pairing without typing; docs/agent-bridge.md).

    Written with `adb shell run-as` into the app's private files/agent-bridge/pair-code: only a debuggable
    build can be written this way, and the code goes through stdin, never a command line. The game reads
    and deletes it on its next launch (line 2: optional bridge origin, e.g. https://127.0.0.1:8443 over
    adb reverse)."""
    if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*(\.[A-Za-z][A-Za-z0-9_]*)+", args.android):
        raise SystemExit("--android: give the app id (game.json \"id\", e.g. com.example.game)")
    adb = [shutil.which("adb") or "adb"] + (["-s", args.serial] if args.serial else [])
    if not args.origin:
        args.origin = usb_origin(adb, args)
    text = code + "\n" + (args.origin + "\n" if args.origin else "")
    script = "mkdir -p files/agent-bridge && cat > files/agent-bridge/pair-code && chmod 600 files/agent-bridge/pair-code"
    r = subprocess.run(adb + ["shell", "run-as", args.android, "sh", "-c", shlex.quote(script)],
                       input=text.encode(), capture_output=True, timeout=60)
    if r.returncode != 0 or r.stdout.strip() or r.stderr.strip():
        raise SystemExit("adb run-as failed (is the Debug build installed and the phone connected?): " +
                         (r.stderr or r.stdout).decode(errors="replace").strip()[:300])
    if args.launch:
        subprocess.run(adb + ["shell", "monkey", "-p", args.android, "-c", "android.intent.category.LAUNCHER", "1"],
                       capture_output=True, timeout=60)


def usb_origin(adb, args):
    """https://127.0.0.1:<port> when the phone reaches the bridge over USB (adb reverse), else None.

    --usb sets up `adb reverse tcp:<port> tcp:<port>` itself; without it an existing reverse of the
    bridge port is detected from `adb reverse --list`."""
    home = Path(args.home).expanduser() if args.home else default_home()
    port = load_state(home).get("port") or DEFAULT_PORT
    want = "tcp:%d" % port
    if getattr(args, "usb", False):
        r = subprocess.run(adb + ["reverse", want, want], capture_output=True, timeout=60)
        if r.returncode == 0:
            return "https://127.0.0.1:%d" % port
        print("adb reverse failed, the phone keeps the LAN address: " +
              (r.stderr or r.stdout).decode(errors="replace").strip()[:300])
        return None
    r = subprocess.run(adb + ["reverse", "--list"], capture_output=True, timeout=60)
    for line in r.stdout.decode(errors="replace").splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[-2] == want and parts[-1] == want:
            print("USB: adb reverse of %s found, the phone uses https://127.0.0.1:%d" % (want, port))
            return "https://127.0.0.1:%d" % port
    return None


def cmd_launch(args):
    """Run a desktop Debug build with a fresh single-use code in AIVERSE_BRIDGE_PAIR_CODE (no typing)."""
    home = Path(args.home).expanduser() if args.home else default_home()
    os.umask(0o077)
    store = Store(str(home / "bridge.db"))
    if not load_state(home).get("build"):
        raise SystemExit("Start the bridge first: run_bridge.py start --project <game folder>")
    cmd = args.command[1:] if args.command[:1] == ["--"] else args.command
    if not cmd:
        raise SystemExit("usage: run_bridge.py launch -- <game executable> [args...]")
    env = dict(os.environ, AIVERSE_BRIDGE_PAIR_CODE=create_pairing(home, store, args.ttl)["code"])
    raise SystemExit(subprocess.call(cmd, env=env))


def cmd_build_args(args):
    home = Path(args.home).expanduser() if args.home else default_home()
    try:
        prof = json.loads((home / "build.json").read_text())
    except (OSError, ValueError):
        raise SystemExit("No bridge profile yet: run_bridge.py start --project <game folder>")
    if args.json:
        print(json.dumps(prof))
    else:
        print(" ".join(["--config", "Debug", "--bridge-origin", prof["origin"], "--bridge-build", prof["build"],
                        "--bridge-project", prof["project"], "--bridge-ca", shlex.quote(prof["ca"])]))


def cmd_status(args):
    home = Path(args.home).expanduser() if args.home else default_home()
    state = load_state(home)
    if not state:
        print("Bridge not set up yet (run_bridge.py start).")
        return
    running = (home / "bridge.pid").exists()
    out = {"running": running, "origin": state.get("origin"), "session_expires": state.get("expires"),
           "port": state.get("port")}
    if running and state.get("host"):
        ctx = ssl.create_default_context(cafile=str(home / "ca.pem"))
        try:
            import http.client
            c = http.client.HTTPSConnection(state["host"], state["port"], context=ctx, timeout=5)
            c.request("GET", "/v1/health")
            out["health"] = c.getresponse().status
        except OSError as e:
            out["health"] = "unreachable (%s)" % e.__class__.__name__
    print(json.dumps(out, indent=1))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--home", help="Bridge home folder (default: $AIVERSE_BRIDGE_HOME or ~/.aiverse/agent-bridge)")
    sub = p.add_subparsers(dest="action", required=True)
    s = sub.add_parser("start", help="Start the bridge (Ctrl+C stops it)")
    s.add_argument("--project", help="Game folder (game.json) the Debug build is made from")
    s.add_argument("--project-hash", help="Explicit 64-hex project identity instead of --project")
    s.add_argument("--engine", help="Engine checkout (default: this repository)")
    s.add_argument("--build", help="Explicit 40-hex build SHA instead of the engine's git HEAD")
    s.add_argument("--host", help="LAN address to serve (default: detected)")
    s.add_argument("--bind", help="Bind address (default: --host; use 0.0.0.0 only if you must)")
    s.add_argument("--port", type=int, default=DEFAULT_PORT)
    s.add_argument("--web-origin", action="append", default=[], metavar="HTTPS_ORIGIN",
                   help="HTTPS origin a web Debug build is served from (CORS allowlist; repeatable), e.g. https://127.0.0.1:8444")
    s.add_argument("--ttl", type=int, default=SESSION_TTL, help="Session lifetime in seconds (60..86400)")
    s.add_argument("--wake", help="'claude' (Claude Code CLI) or a command run on new feedback (no shell)")
    s.add_argument("--no-pair", action="store_true", help="Do not create a pairing code at start")
    s.add_argument("--code-file", help="Write the pairing code to this private file instead of only printing it")
    s.add_argument("--quiet", action="store_true", help="No banner (automation); request lines stay")
    s.set_defaults(func=cmd_start)
    pr = sub.add_parser("pair", help="New single-use pairing code (fresh session if the old one is paired)")
    pr.add_argument("--ttl", type=int, default=SESSION_TTL)
    pr.add_argument("--code-file")
    pr.add_argument("--android", metavar="APP_ID", help="Push the code into this installed Debug app (adb run-as); it pairs on its next launch")
    pr.add_argument("--serial", help="adb device serial (with --android)")
    pr.add_argument("--origin", help="Bridge origin for the device, e.g. https://127.0.0.1:8443 over adb reverse (with --android)")
    pr.add_argument("--launch", action="store_true", help="Start the app after pushing the code (with --android)")
    pr.add_argument("--usb", action="store_true", help="Phone over USB: set up adb reverse of the bridge port and use https://127.0.0.1 (with --android; an existing reverse is detected without it)")
    pr.set_defaults(func=cmd_pair)
    la = sub.add_parser("launch", help="Run a desktop Debug build that pairs by itself: launch -- <game> [args]")
    la.add_argument("--ttl", type=int, default=SESSION_TTL)
    la.add_argument("command", nargs=argparse.REMAINDER)
    la.set_defaults(func=cmd_launch)
    b = sub.add_parser("build-args", help="aiversebuild flags for a MARKUP Debug build against this bridge")
    b.add_argument("--json", action="store_true")
    b.set_defaults(func=cmd_build_args)
    st = sub.add_parser("status")
    st.set_defaults(func=cmd_status)
    args = p.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
