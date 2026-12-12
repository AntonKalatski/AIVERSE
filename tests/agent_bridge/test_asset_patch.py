import json
import pathlib
import struct
import sys
import unittest

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[2]/"tools"/"agent_bridge"))
import pack_asset
from store import PATCH_KINDS

WAV=b"RIFF"+b"\x00"*40
OBJ=b"v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"


def header(packet, magic):
    n=struct.unpack("<I",packet[len(magic):len(magic)+4])[0]
    return json.loads(packet[len(magic)+4:len(magic)+4+n]), packet[len(magic)+4+n:]


class AssetPackTests(unittest.TestCase):
    def test_model(self):
        p=pack_asset.model_packet("model:crate","crate.obj",OBJ)
        h,body=header(p,pack_asset.MODEL_MAGIC)
        self.assertEqual(h,{"format":"obj","bytes":len(OBJ)})
        self.assertEqual(body,OBJ)
        for target,name,data in (("model:crate","crate.gltf",OBJ),("sound:x","a.obj",OBJ),
                                 ("model:crate","a.glb",OBJ),("model:../x","a.obj",OBJ),("model:a","a.obj",b"x")):
            with self.assertRaises(pack_asset.PackError): pack_asset.model_packet(target,name,data)

    def test_gltf_to_glb(self):
        import base64,tempfile
        with tempfile.TemporaryDirectory() as d:
            d=pathlib.Path(d); (d/"tex").mkdir()
            pos=struct.pack("<9f",0,0,0,1,0,0,0,1,0)
            (d/"hero.bin").write_bytes(pos+b"\x01\x02")
            png=b"\x89PNG\r\n\x1a\n"+b"\x00"*20
            (d/"tex"/"skin a.png").write_bytes(png)
            doc={"asset":{"version":"2.0"},"buffers":[{"uri":"hero.bin","byteLength":38},
                 {"uri":"data:application/octet-stream;base64,"+base64.b64encode(b"\x07"*4).decode(),"byteLength":4}],
                 "bufferViews":[{"buffer":0,"byteLength":36},{"buffer":1,"byteLength":4}],
                 "images":[{"uri":"tex/skin%20a.png"}]}
            (d/"hero.gltf").write_text(json.dumps(doc))
            glb=pack_asset.gltf_to_glb(d/"hero.gltf")
            self.assertEqual(glb[:4],b"glTF")
            self.assertEqual(struct.unpack("<I",glb[8:12])[0],len(glb))
            jl=struct.unpack("<I",glb[12:16])[0]
            out=json.loads(glb[20:20+jl])
            bin_=glb[20+jl+8:]
            self.assertEqual(out["buffers"],[{"byteLength":len(bin_)}])
            self.assertEqual(out["bufferViews"][0],{"buffer":0,"byteLength":36,"byteOffset":0})
            self.assertEqual(out["bufferViews"][1]["byteOffset"],40)
            self.assertEqual(bin_[40:44],b"\x07"*4)
            iv=out["bufferViews"][out["images"][0]["bufferView"]]
            self.assertEqual(bin_[iv["byteOffset"]:iv["byteOffset"]+iv["byteLength"]],png)
            self.assertEqual(out["images"][0]["mimeType"],"image/png")
            self.assertNotIn("uri",json.dumps(out))
            p=pack_asset.model_packet("model:hero","model.glb",glb)
            self.assertEqual(header(p,pack_asset.MODEL_MAGIC)[0]["format"],"glb")
            for bad in ("../hero.bin","/etc/hosts","file:///x.bin","C:\\x.bin","missing.bin"):
                doc2=dict(doc); doc2["buffers"]=[{"uri":bad,"byteLength":1}]; doc2["bufferViews"]=[]; doc2["images"]=[]
                (d/"bad.gltf").write_text(json.dumps(doc2))
                with self.assertRaises(pack_asset.PackError): pack_asset.gltf_to_glb(d/"bad.gltf")

    def test_sound(self):
        p=pack_asset.sound_packet("sound:shot",[WAV,b"OggS"+b"\x00"*20])
        h,body=header(p,pack_asset.SOUND_MAGIC)
        self.assertEqual(h,{"clips":[len(WAV),24]})
        self.assertEqual(len(body),len(WAV)+24)
        for target,clips in (("sound:",[WAV]),("sound:x",[]),("sound:x",[b"MZ"+b"\x00"*20]),("sound:x",[WAV]*9)):
            with self.assertRaises(pack_asset.PackError): pack_asset.sound_packet(target,clips)

    def test_kinds(self):
        self.assertTrue({"Object","Model","Sound"}<=PATCH_KINDS)


if __name__=="__main__":
    unittest.main()
