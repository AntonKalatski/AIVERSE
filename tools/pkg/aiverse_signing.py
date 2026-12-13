"""Ed25519 signatures for the package catalog, without third-party modules (Studio runs this with the system Python).

Pure-Python RFC 8032 Ed25519. Verification is used by Studio (Plugin Manager) and the package tool; signing is used
by the publisher (tools/studio-plugins/sign.py). It is not constant-time: sign only on the publisher's own machine
or CI, never on input from others.

Keys and signatures travel as base64 of the raw 32-byte public key and 64-byte signature.
"""
import base64
import hashlib

_P = 2 ** 255 - 19
_L = 2 ** 252 + 27742317777372353535851937790883648493
_D = -121665 * pow(121666, _P - 2, _P) % _P
_I = pow(2, (_P - 1) // 4, _P)


def _inv(x):
    return pow(x, _P - 2, _P)


def _x_from_y(y, sign):
    if y >= _P:
        return None
    x2 = (y * y - 1) * _inv(_D * y * y + 1) % _P
    if x2 == 0:
        return None if sign else 0
    x = pow(x2, (_P + 3) // 8, _P)
    if (x * x - x2) % _P:
        x = x * _I % _P
    if (x * x - x2) % _P:
        return None
    if (x & 1) != sign:
        x = _P - x
    return x


_GY = 4 * _inv(5) % _P
_G = (_x_from_y(_GY, 0), _GY, 1, _x_from_y(_GY, 0) * _GY % _P)
_ZERO = (0, 1, 1, 0)


def _add(a, b):
    x1, y1, z1, t1 = a
    x2, y2, z2, t2 = b
    aa = (y1 - x1) * (y2 - x2) % _P
    bb = (y1 + x1) * (y2 + x2) % _P
    cc = 2 * t1 * t2 * _D % _P
    dd = 2 * z1 * z2 % _P
    e, f, g, h = bb - aa, dd - cc, dd + cc, bb + aa
    return (e * f % _P, g * h % _P, f * g % _P, e * h % _P)


def _mul(s, p):
    q = _ZERO
    while s:
        if s & 1:
            q = _add(q, p)
        p = _add(p, p)
        s >>= 1
    return q


def _equal(a, b):
    return (a[0] * b[2] - b[0] * a[2]) % _P == 0 and (a[1] * b[2] - b[1] * a[2]) % _P == 0


def _encode(p):
    zi = _inv(p[2])
    x, y = p[0] * zi % _P, p[1] * zi % _P
    return int.to_bytes(y | ((x & 1) << 255), 32, "little")


def _decode(data):
    if len(data) != 32:
        return None
    y = int.from_bytes(data, "little")
    sign = y >> 255
    y &= (1 << 255) - 1
    x = _x_from_y(y, sign)
    return None if x is None else (x, y, 1, x * y % _P)


def _h(*parts):
    return int.from_bytes(hashlib.sha512(b"".join(parts)).digest(), "little")


def _expand(seed):
    if len(seed) != 32:
        raise ValueError("An Ed25519 private key is 32 bytes")
    h = hashlib.sha512(seed).digest()
    a = int.from_bytes(h[:32], "little")
    a &= (1 << 254) - 8
    a |= 1 << 254
    return a, h[32:]


def public_key(seed: bytes) -> bytes:
    """The 32-byte public key of a 32-byte private key (seed)."""
    a, _ = _expand(seed)
    return _encode(_mul(a, _G))


def sign(seed: bytes, message: bytes) -> bytes:
    a, prefix = _expand(seed)
    pub = _encode(_mul(a, _G))
    r = _h(prefix, message) % _L
    big_r = _encode(_mul(r, _G))
    s = (r + _h(big_r, pub, message) * a) % _L
    return big_r + int.to_bytes(s, 32, "little")


def verify(public: bytes, message: bytes, signature: bytes) -> bool:
    if len(public) != 32 or len(signature) != 64:
        return False
    a = _decode(public)
    big_r = _decode(signature[:32])
    if a is None or big_r is None:
        return False
    s = int.from_bytes(signature[32:], "little")
    if s >= _L:
        return False
    k = _h(signature[:32], public, message) % _L
    return _equal(_mul(s, _G), _add(big_r, _mul(k, a)))


def b64(data: bytes) -> str:
    return base64.b64encode(data).decode("ascii")


def unb64(text, size):
    """Decodes base64 of exactly `size` bytes, or returns None."""
    if not isinstance(text, str) or len(text) > 128:
        return None
    try:
        data = base64.b64decode(text.strip(), validate=True)
    except ValueError:
        return None
    return data if len(data) == size else None


def verify_b64(public_b64, message: bytes, signature_b64) -> bool:
    public, signature = unb64(public_b64, 32), unb64(signature_b64, 64)
    return bool(public and signature) and verify(public, message, signature)


def build_message(plugin_id: str, version: str, target: str, sha256: str, size: int) -> bytes:
    """What an author signs for one release of a catalog entry: id, version, build target and the archive digest."""
    return "\n".join(["aiverse-build-1", plugin_id, version, target, sha256, str(int(size))]).encode()
