"""Source contracts for Scene transform tools and native InputFlow ownership."""
import pathlib, unittest
ROOT = pathlib.Path(__file__).resolve().parents[2]
def read(p): return (ROOT / p).read_text(encoding="utf-8")

class SceneToolsContract(unittest.TestCase):
    def test_native_tools(self):
        scene = read("apps/studio-native/StudioScene.cpp")
        for name in ("beginTransformDrag", "updateTransformDrag", "endTransformDrag", "dragPreview", "drawTransformGizmo", "transformCaption"):
            self.assertIn("StudioScene::" + name, scene)
        self.assertIn("TransformTool::Rotate", scene)
        self.assertIn("TransformTool::Scale", scene)
        self.assertEqual(scene.count("proxies_=studioDocumentProxies(doc"), 1, "single cached document-proxy rebuild path")
    def test_loaded_models_keep_local_axes_for_drawing_picking_and_drag(self):
        scene=read("apps/studio-native/StudioScene.cpp")
        loop=scene[scene.index("for(auto& cached:proxyDraws_)"):]
        skip=loop.index("if(cached.water || cached.hasModel)continue;")
        self.assertIn("frame=cached.frame",loop[:skip])
        self.assertIn("selectedAxesValid_=true",loop[:skip])
        for method in ("transformGizmoHit", "beginTransformDrag", "drawTransformGizmo"):
            body=scene.split("StudioScene::"+method+"(",1)[1].split("\n}",1)[0]
            self.assertIn("handleAxes(axes)",body)
        self.assertIn("drag_.moveOffset=drag_.dir*delta",scene)
        bar=read("apps/studio-web/src/components/SceneToolbar.tsx")
        self.assertIn("state.local||state.tool==='scale'",bar)

    def test_host_keys_and_commit(self):
        shell = read("apps/studio-native/mac/Main.mm")
        host = read("apps/studio-native/StudioHost.cpp")
        self.assertIn("case 15: key=K::R", shell)
        actions = read("apps/studio-native/StudioSceneShortcutInput.h")
        for key, action, tool in (("Q", "Hand", 0), ("W", "Move", 1),
                                  ("E", "Rotate", 2), ("R", "Scale", 3)):
            self.assertIn(f'base.bind("{action}",{{Device::Keyboard,int(Key::{key})}}', actions)
            self.assertIn(f"case A::{action}:setTool({tool});", host)
            self.assertNotRegex(host, rf"case\s+K::{key}\s*:\s*setTool\(")
        self.assertIn("sceneShortcuts_.resolve(shortcut)", host)
        self.assertIn("event.isARepeat", shell)
        self.assertIn("forwardSceneKey:event down:NO", shell)
        self.assertIn('request("studio.setProperties"', host, "a drag commits one undo step")
        self.assertIn('kind == "tool"', host)
        self.assertIn('"viewport.action"', host)
        self.assertIn('"viewport.tool"', host)
        for cls in ("StudioShell", "StudioMetalView", "StudioFileDropWebView"):
            self.assertEqual(shell.count("@implementation " + cls + "\n"), 1, cls + " implemented once")
    def test_web_toolbar(self):
        bar = read("apps/studio-web/src/components/SceneToolbar.tsx")
        for key in ("'view'", "'move'", "'rotate'", "'scale'", "snapRotate", "gizmos"):
            self.assertIn(key, bar)
        web = read("apps/studio-web/src/components/ViewportPlaceholder.tsx")
        self.assertNotIn("SCENE_TOOL_KEYS", web, "physical shortcuts are native InputFlow actions")
        self.assertNotIn("studio:scene-tool", web)
        self.assertIn("event !== 'viewport.tool'", bar)

    def test_composite_input_has_one_ordered_edge_owner(self):
        web = read("apps/studio-web/src/components/ViewportPlaceholder.tsx")
        host = read("apps/studio-native/StudioHost.cpp")
        app = read("apps/studio-web/src/App.tsx")
        self.assertIn("queuePointer({kind:'sceneKey'", web)
        self.assertIn("queuePointer({kind:'scenePointer',phase", web)
        queue = read("apps/studio-web/src/sceneInputQueue.ts")
        self.assertIn("new SceneInputQueue<ScenePointerRequest>", web)
        self.assertIn("send:sample=>invoke('studio.viewportInput',sample)", web)
        self.assertIn("await this.options.send({...sample,captureGeneration:generation", queue)
        self.assertIn("this.entries.length>=128", queue)
        self.assertIn("queuePointer({kind:'scenePointer',cancel:true})", web)
        self.assertIn('if(kind=="sceneKey")', host)
        self.assertIn("sceneKey(code,input.getBool", host)
        # The global listener must explicitly yield to the Scene before it
        # dispatches Duplicate, independent of listener registration order.
        guard = app.index("if(key==='d'&&event.target instanceof HTMLElement")
        dispatch = app.index("detail: 'duplicate'", guard)
        self.assertIn('[data-scene-input="true"]', app[guard:dispatch])
        self.assertIn("return;", app[guard:dispatch])

    def test_touch_excludes_competing_physical_input(self):
        web = read("apps/studio-web/src/components/ViewportPlaceholder.tsx")
        host = read("apps/studio-native/StudioHost.cpp")
        nav = read("apps/studio-native/StudioSceneNavigationInput.h")
        self.assertIn("queuePointer({kind:'cameraDevice',device:'touch'", web)
        self.assertIn("touchIds.current.clear();drag.current=null;", web)
        self.assertIn("if(touchIds.current.size){keys.clear();lastTick=0;return;}", web)
        gate = host.index("if(down&&sceneNavigation_.touchActive())")
        self.assertLess(gate, host.index("sceneShortcuts_.resolve(shortcut)", gate))
        self.assertIn("if(physical==PK::Escape&&!repeat)cancelScenePointer();", host)
        self.assertIn("if(sceneEditInput_.held()||sceneNavigation_.touchActive())return ok();", host)
        self.assertIn("if(contacts_.size()==1){cancelPad();heldMs_=0;}", nav)
        self.assertIn("if(touchActive()){cancelPad();return {};}", nav)
        self.assertIn("if(touchActive()){heldMs_=0;return {};}", nav)

    def test_transform_capture_is_revision_fenced_and_consumed_once(self):
        host = read("apps/studio-native/StudioHost.cpp")
        scene = read("apps/studio-native/StudioScene.cpp")
        begin = host[host.index("bool StudioHost::moveBegin("):host.index("void StudioHost::moveUpdate(")]
        update = host[host.index("void StudioHost::moveUpdate("):host.index("void StudioHost::moveEnd(")]
        end = host[host.index("void StudioHost::moveEnd("):host.index("void StudioHost::marquee(")]
        self.assertIn("transformDragScope_=scope", begin)
        self.assertIn("transformDragScope_!=session_->graphDocumentScope().dump(-1)", update)
        self.assertIn("transformDragScope_!=session_->graphDocumentScope().dump(-1)", end)
        self.assertLess(end.index("transformDragScope_.clear()"), end.index("preview_->endTransformDrag()"))
        self.assertIn("if(commit&&(!commit->expectedRevision||", end)
        self.assertIn("d.expectedRevision=terrainRevision_;", scene)
        self.assertNotIn("if(selectedOrientedCollider_)d.expectedRevision", scene)
        self.assertIn("if(st.move||transformActive)preview_->clearTransformPreview();", host)

    def test_capture_lifecycle_reconciles_external_edits_and_tool_switches(self):
        host = read("apps/studio-native/StudioHost.cpp")
        scene = read("apps/studio-native/StudioScene.cpp")
        begin = host.index("bool StudioHost::reconcileSceneCapture()")
        end = host.index("void StudioHost::sceneMouse(", begin)
        guard = host[begin:end]
        self.assertIn("sceneEditEpoch_!=scope.getStr", guard)
        self.assertIn("mouse_.stroke?!session_->strokeActive():sceneEditRevision_!=scope.getStr", guard)
        self.assertIn("if(staleTransform||stalePointer){cancelScenePointer();return false;}", guard)
        self.assertIn("if(!reconcileSceneCapture()&&phase!=0)return;", host)
        tick = host[host.index("void StudioHost::tick() {"):]
        tick = tick[:tick.index("\n}")]
        self.assertLess(tick.index("reconcileSceneCapture();"), tick.index("pollSceneMarkup();"))
        self.assertLess(tick.index("pollSceneMarkup();"), tick.index("reapPreviewProjects();"))
        self.assertIn("reconcileSceneCapture();\n    if (reply.has", host)
        self.assertIn("if(int(onScene([&]{return preview_->transformTool();}))==tool)return;", host)
        self.assertIn("if(tool_==tool)return;", scene)
        self.assertIn("if(t==names[i])setTool(i);", host)
        self.assertIn("if(method==\"studio.openMap\"||method==\"studio.newMap\")cancelScenePointer();", host)
        self.assertIn("shortcut.captured=sceneEditInput_.held()||!transformDragScope_.empty();", host)

    def test_focus_and_selection_fence_native_capture(self):
        host = read("apps/studio-native/StudioHost.cpp")
        web = read("apps/studio-web/src/components/ViewportPlaceholder.tsx")
        self.assertIn("transformDragSelection_!=session_->selectedObjectIds()", host)
        self.assertIn("capturedSelection.empty()||commit->id!=capturedSelection.back()", host)
        self.assertIn("sceneEditSelection_!=session_->selectedObjectIds()", host)
        self.assertIn("if(!transformDragScope_.empty()&&!sceneEditInput_.held())return;", host)
        self.assertIn("if(sceneCaptureActive()||sceneNavigation_.touchActive())return false;", host)
        self.assertIn("if(!senderFocused||platform_.gameFocused())", host)
        self.assertIn("if(sender&&sceneInputGeneration_.owner()==sender)cancelScenePointer();", host)
        self.assertIn("if(sceneInputGeneration_.owner()!=sender||sceneCaptureActive()", host)
        self.assertIn("if(focused&&!gameInputFocused_)", host)
        self.assertIn("sceneNode.addEventListener('focusout',focusout)", web)
        self.assertIn("sceneNode.removeEventListener('focusout',focusout)", web)

    def test_capture_generation_rejects_stale_edges(self):
        host = read("apps/studio-native/StudioHost.cpp")
        web = read("apps/studio-web/src/components/ViewportPlaceholder.tsx")
        gate = read("apps/studio-native/StudioSceneCaptureGeneration.h")
        self.assertIn("sceneInputGeneration_.retire();", host)
        self.assertIn("sceneInputGeneration_.accept(sender,id", host)
        self.assertIn("sequence<=sequence_", gate)
        queue = read("apps/studio-web/src/sceneInputQueue.ts")
        self.assertIn("if(!start)continue;", queue)
        self.assertIn("if(epoch!==this.epochValue||!this.generation)continue;", queue)
        self.assertIn("captureSequence:String(++this.sequence)", queue)
        self.assertIn("phase==='down',phase==='down'", web)
        self.assertIn("...(previous?{captureGeneration:previous}:{})", queue)
        cancel = queue.index("if(cancel){")
        rejected = queue.index("}else if(result.captureRejected||result.ok===false)", cancel)
        self.assertNotIn("this.entries=[]", queue[cancel:rejected])
        self.assertNotIn("this.options.reset()", queue[cancel:rejected])
        self.assertIn("if(!cancel&&epoch===this.epochValue)", queue)

    def test_idle_recovery_and_diagnostic_ownership(self):
        host = read("apps/studio-native/StudioHost.cpp")
        web = read("apps/studio-web/src/components/ViewportPlaceholder.tsx")
        panel = read("apps/studio-web/src/panels/PreviewInputSettings.tsx")
        self.assertIn("available&&sceneInputGeneration_.mayRecover(sender)", host)
        self.assertIn("sceneInputGeneration_.noteOverflow();", host)
        self.assertIn("sceneInputGeneration_.noteRecovery();", host)
        self.assertIn('result.set("captureDiagnostics",std::move(diagnostics))', host)
        queue = read("apps/studio-web/src/sceneInputQueue.ts")
        self.assertIn("await this.rejected(acquired,epoch);", queue)
        self.assertIn("await this.rejected(result,epoch,sample.kind!=='sceneCaptureHeartbeat');", queue)
        self.assertIn("if(allowRecovery)await this.recoverIdle(reply,this.epochValue);", queue)
        self.assertIn("padGate.current.reset()", web)
        self.assertIn("element.current.releasePointerCapture(id)", web)
        self.assertIn("Scene InputFlow diagnostics", panel)
        self.assertIn("invoke('studio.sceneInput.get',{})", panel)
        self.assertIn("pressedEdges.current.clear()", web)
        self.assertIn("pressedEdges.current.down(key,event.repeat)", web)
        self.assertIn("if(pressed&&focused()&&accepted(key))edge(event,false,key);", web)
        self.assertIn("edgeEpoch===queue.epoch", web)
        self.assertIn("entry.sample.captureOverflow===true", queue)
        self.assertIn("queue.supersedePending();", web)

    def test_scene_rpc_deadline_is_physical_only(self):
        bridge = read("apps/studio-web/src/bridge.ts")
        self.assertIn("SCENE_INPUT_RPC_TIMEOUT_MS = 1500", bridge)
        self.assertIn("method === 'studio.viewportInput' &&", bridge)
        self.assertIn("if(!pending.delete(id))return;", bridge)
        self.assertIn("SCENE_INPUT_RPC_TIMEOUT_MS) : interactive ? null", bridge)

    def test_watchdog_and_heartbeat_are_lease_only(self):
        host = read("apps/studio-native/StudioHost.cpp")
        gate = read("apps/studio-native/StudioSceneCaptureGeneration.h")
        queue = read("apps/studio-web/src/sceneInputQueue.ts")
        web = read("apps/studio-web/src/components/ViewportPlaceholder.tsx")
        bridge = read("apps/studio-web/src/bridge.ts")
        self.assertIn("leaseTimeoutMs=4000", gate)
        self.assertIn("if(sceneInputGeneration_.expire(sceneInputNowMs()))cancelScenePointer();", host)
        self.assertGreaterEqual(host.count("if(!projectLoading_)expireSceneInputLease();"), 2)
        self.assertIn("SCENE_CAPTURE_HEARTBEAT_MS=500", queue)
        self.assertIn("if(!this.generation||this.running||this.entries.length||!this.options.canRecover())return;", queue)
        self.assertIn("queue.heartbeat();", web)
        self.assertIn("'sceneCaptureAcquire','sceneCaptureHeartbeat'", bridge)
        self.assertLess(host.index("sceneInputGeneration_.noteHeartbeat();"), host.index("auto result=viewportInput(input);", host.index("sceneInputGeneration_.noteHeartbeat();")))

class WebRobustnessContract(unittest.TestCase):
    def test_property_field_hooks_before_early_returns(self):
        src = read("apps/studio-web/src/components/PropertyField.tsx")
        self.assertLess(src.index("const scrub = useRef"), src.index("if (property.type === 'asset' || property.reference)"),
                        "hooks after an early return crash React when a row changes type")
    def test_panels_have_error_boundary(self):
        self.assertIn("<PanelErrorBoundary", read("apps/studio-web/src/App.tsx"))

if __name__ == "__main__":
    unittest.main()
