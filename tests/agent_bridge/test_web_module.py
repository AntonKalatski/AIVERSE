"""livepatch-web-code (4.2.0): WebAssembly side modules uploaded by the agent and fetched by the device by hash."""
import base64
import hashlib
import json
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[2]/"tools"/"agent_bridge"))
from store import Store, BridgeError, wasm_side_module, MAX_MODULE

IMAGE=base64.b64encode(b"\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDR"+
                       (1).to_bytes(4,"big")*2+b"\x08\x06\x00\x00\x00"+b"\x00"*4).decode()
BUILD,PROJECT="a"*40,"b"*64


def side_module(body=b"\x01\x04\x01\x60\x00\x00"):
    # magic + version, custom section 0 { name "dylink.0", one empty subsection }, then a type section.
    payload=bytes([8])+b"dylink.0"+b"\x01\x04\x00\x00\x00\x00"
    return b"\0asm\x01\0\0\0"+bytes([0,len(payload)])+payload+body


def b64(data):
    return base64.b64encode(data).decode()


class WebModuleTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.store=Store(pathlib.Path(self.tmp.name)/"bridge.sqlite")
        s=self.store.create_session(BUILD,PROJECT)
        self.agent,self.device=s["agent_token"],s["device_token"]
        self.fb="1"*32
        self.store.submit_feedback(self.device,self.fb,1,7,42,0,"pulse twice as strong",IMAGE,IMAGE)

    def tearDown(self):
        self.tmp.cleanup()

    def propose(self,pid,sha,target="code:pulse",kind="Logic"):
        payload=b64(json.dumps({"code":sha}).encode())
        return self.store.propose_patch(self.agent,self.fb,pid,kind,target,payload)

    def test_side_module_shape(self):
        self.assertTrue(wasm_side_module(side_module()))
        plain=b"\0asm\x01\0\0\0\x01\x04\x01\x60\x00\x00"           # a main module / no dylink.0 first
        for bad in (b"",b"\0asm",plain,b"\0asm\x02\0\0\0"+side_module()[8:],
                    b"\0asm\x01\0\0\0\x00\x7f"+b"x"*4,b"ELF"+side_module()):
            self.assertFalse(wasm_side_module(bad),bad[:16])

    def test_upload_then_device_fetches_exactly_the_proposed_hash(self):
        data=side_module()
        up=self.store.upload_module(self.agent,"pulse",b64(data))
        sha=hashlib.sha256(data).hexdigest()
        self.assertEqual(up["sha256"],sha)
        self.assertEqual(up["target"],"code:pulse")
        self.assertEqual(up["payload"],{"code":sha})
        self.assertTrue(self.store.upload_module(self.agent,"pulse",b64(data))["duplicate"])
        with self.assertRaises(BridgeError): self.store.upload_module(self.agent,"other",b64(data))   # same bytes, other id
        pid="2"*32
        self.propose(pid,sha)
        got=self.store.get_module(self.device,pid,sha)
        self.assertEqual(base64.b64decode(got["module"]),data)
        self.assertEqual(got["sha256"],sha)

    def test_refusals(self):
        data=side_module()
        sha=hashlib.sha256(data).hexdigest()
        with self.assertRaises(BridgeError): self.store.upload_module(self.device,"pulse",b64(data))   # agent only
        for bad_id in ("","Pulse","1x","a/b","x"*49):
            with self.assertRaises(BridgeError): self.store.upload_module(self.agent,bad_id,b64(data))
        with self.assertRaises(BridgeError): self.store.upload_module(self.agent,"pulse",b64(b"\0asm\x01\0\0\0"))
        with self.assertRaises(BridgeError):
            self.store.upload_module(self.agent,"pulse",b64(side_module(b"\0"*(MAX_MODULE+1))))
        pid,other="2"*32,"3"*32
        self.propose(pid,sha)
        with self.assertRaises(BridgeError): self.store.get_module(self.device,pid,sha)   # not uploaded yet
        self.store.upload_module(self.agent,"pulse",b64(data))
        with self.assertRaises(BridgeError): self.store.get_module(self.agent,pid,sha)    # device only
        with self.assertRaises(BridgeError): self.store.get_module(self.device,pid,"c"*64) # another hash
        with self.assertRaises(BridgeError): self.store.get_module(self.device,"4"*32,sha) # unknown patch
        self.propose(other,sha,target="code:other")                                       # module id differs
        with self.assertRaises(BridgeError): self.store.get_module(self.device,other,sha)
        rules="5"*32
        self.store.propose_patch(self.agent,self.fb,rules,"Logic","rules",b64(json.dumps({"code":sha}).encode()))
        with self.assertRaises(BridgeError): self.store.get_module(self.device,rules,sha)  # not a code: target
        self.store.report_patch(self.device,pid,"accepted","ok")
        with self.assertRaises(BridgeError): self.store.get_module(self.device,pid,sha)   # resolved


if __name__=="__main__":
    unittest.main()
