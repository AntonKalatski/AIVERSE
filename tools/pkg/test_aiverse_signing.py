"""Offline test of tools/pkg/aiverse_signing.py against RFC 8032 Ed25519 test vectors."""
from pathlib import Path
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import aiverse_signing as s  # noqa: E402

VECTORS = [  # RFC 8032 section 7.1: secret key, public key, message, signature
    ("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
     "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
     "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"),
    ("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
     "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
     "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"),
    ("c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7",
     "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", "af82",
     "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a"),
]
for seed, pub, msg, sig in VECTORS:
    seed, pub, msg, sig = (bytes.fromhex(x) for x in (seed, pub, msg, sig))
    assert s.public_key(seed) == pub
    assert s.sign(seed, msg) == sig
    assert s.verify(pub, msg, sig)
    assert not s.verify(pub, msg + b"!", sig)
    bad = bytearray(sig)
    bad[40] ^= 1
    assert not s.verify(pub, msg, bytes(bad))
    assert s.verify_b64(s.b64(pub), msg, s.b64(sig)) and not s.verify_b64("x", msg, s.b64(sig))
assert s.unb64("AAAA", 32) is None and s.unb64(None, 32) is None
assert s.build_message("p", "1.0.0", "t", "0" * 64, 5) == b"aiverse-build-1\np\n1.0.0\nt\n" + b"0" * 64 + b"\n5"
print("PASS aiverse_signing: RFC 8032 vectors, tamper rejection, base64 helpers")
