import http.client
import json
import pathlib
import sys
import tempfile
import threading
import unittest
from http.server import HTTPServer

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[2]/"tools"/"agent_bridge"))
from device_http import DeviceHandler, valid_web_origin
from store import Store
from test_store import IMAGE, PAYLOAD


class DeviceHttpTests(unittest.TestCase):
    def setUp(self):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.store=Store(pathlib.Path(tmp.name)/"bridge.sqlite")
        self.scope=self.store.create_session("a"*40,"b"*64)
        self.server=HTTPServer(("127.0.0.1",0),DeviceHandler)
        self.server.store=self.store
        worker=threading.Thread(target=self.server.serve_forever,daemon=True)
        worker.start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(worker.join,5)
        self.addCleanup(self.server.shutdown)

    def post(self,path,data,token=None):
        headers={"Content-Type":"application/json"}
        if token: headers["Authorization"]="Bearer "+token
        conn=http.client.HTTPConnection("127.0.0.1",self.server.server_port,timeout=5)
        try:
            conn.request("POST",path,body=json.dumps(data).encode(),headers=headers)
            r=conn.getresponse()
            return r.status,json.loads(r.read())
        finally:
            conn.close()

    def test_browser_origin_and_preflight(self):
        origin="https://game.example.invalid"
        self.server.web_origins=frozenset({origin})
        self.assertTrue(valid_web_origin(origin))
        for bad in ("http://game.example.invalid", "https://game.example.invalid/path",
                    "https://user@game.example.invalid", "*", "null"):
            self.assertFalse(valid_web_origin(bad))
        def req(method, headers, body=None):
            conn=http.client.HTTPConnection("127.0.0.1",self.server.server_port,timeout=5)
            try:
                conn.request(method,"/v1/patches",body=body,headers=headers)
                r=conn.getresponse()
                result=(r.status,r.getheader("Access-Control-Allow-Origin"))
                r.read()
                return result
            finally:
                conn.close()
        headers={"Origin":origin,"Access-Control-Request-Method":"POST",
                 "Access-Control-Request-Headers":"authorization, content-type"}
        self.assertEqual(req("OPTIONS",headers),(204,origin))
        self.assertEqual(req("OPTIONS",{**headers,"Origin":"https://other.invalid"}),(403,None))
        self.assertEqual(req("OPTIONS",{**headers,"Access-Control-Request-Method":"GET"}),(403,origin))
        token=self.scope["device_token"]
        post={"Origin":origin,"Content-Type":"application/json","Authorization":"Bearer "+token}
        self.assertEqual(req("POST",post,"{}"),(200,origin))
        self.assertEqual(req("POST",{**post,"Origin":"null"},"{}"),(403,None))
        self.assertEqual(req("POST",{**post,"Authorization":"Bearer "+self.scope["agent_token"]},"{}"),(400,origin))

    def test_device_roundtrip(self):
        agent=self.scope["agent_token"]
        grant=self.store.create_pairing(agent)
        pair={"code":grant["code"],"build":"a"*40,"project":"b"*64}
        status,response=self.post("/v1/pair",pair)
        self.assertEqual(status,200)
        token=response["device_token"]
        self.assertEqual(self.post("/v1/pair",pair)[0],400)
        feedback={"feedback_id":"1"*32,"epoch":1,"serial":7,"tick":42,
                  "revision":0,"task":"fix","original":IMAGE,"marked":IMAGE}
        self.assertEqual(self.post("/v1/feedback",feedback,agent)[0],400)
        self.assertEqual(self.post("/v1/feedback",feedback,token)[0],200)
        self.store.propose_patch(agent,"1"*32,"2"*32,"Material","material:wood",PAYLOAD)
        self.assertEqual(self.post("/v1/patches",{},token)[1][0]["status"],"queued")
        status,proposal=self.post("/v1/patch",{"patch_id":"2"*32},token)
        self.assertEqual(status,200)
        self.assertEqual(proposal["feedback_id"],"1"*32)
        self.assertTrue(proposal["requires_local_approval"])
        self.assertEqual(self.post("/v1/patch",{"patch_id":"2"*32},agent)[0],400)
        # Stage 36: owner options, relaunch upload and the receipt's optional "option" field.
        import base64
        from test_relaunch import bundle
        self.store.propose_patch(agent,"1"*32,"3"*32,"Logic","native:pulse",PAYLOAD,["preview","relaunch"])
        self.assertEqual(self.post("/v1/patch",{"patch_id":"3"*32},token)[1]["options"],["preview","relaunch"])
        data=base64.b64encode(bundle("3"*32)).decode()
        self.assertEqual(self.post("/v1/relaunch",{"patch_id":"3"*32,"bundle":data,"x":1},token)[0],400)
        self.assertEqual(self.post("/v1/relaunch",{"patch_id":"3"*32,"bundle":data},agent)[0],400)
        self.assertEqual(self.post("/v1/relaunch",{"patch_id":"3"*32,"bundle":data},token)[0],200)
        receipt={"patch_id":"3"*32,"status":"relaunch","receipt":"bundle uploaded"}
        self.assertEqual(self.post("/v1/receipt",receipt,token)[0],400)
        status,result=self.post("/v1/receipt",dict(receipt,option="relaunch"),token)
        self.assertEqual((status,result["option"]),(200,"relaunch"))
        local={"feedback_id":"1"*32,"patch_id":"4"*32,"kind":"Object","target":"entity:1:1",
               "payload":PAYLOAD,"status":"accepted","receipt":"edited in MARKUP"}
        self.assertEqual(self.post("/v1/local-patch",local,agent)[0],400)
        self.assertEqual(self.post("/v1/local-patch",local,token)[1]["origin"],"local")
        status,state=self.post("/v1/patch-state",{"patch_id":"3"*32},token)
        self.assertEqual((status,state["logic"]["state"],state["options"]),(200,"hot_relaunch_required",["preview","relaunch"]))
        self.store.revoke(self.scope["session"])
        self.assertEqual(self.post("/v1/patches",{},token)[0],401)   # revoked token: the device forgets its saved session


if __name__=="__main__":
    unittest.main()
