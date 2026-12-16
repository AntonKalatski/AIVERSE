// Included in the standalone Debug test host only. Drive the normal pause,
// picker and local save path. The fixture never pairs or requests a patch.
    bool traceFixture_=false;
    std::optional<std::uint64_t> tracePick_;

    void traceFixtureStep() {
        auto fail=[this](const char* reason){e2eFail(reason);platform::requestQuit();};
        if(e2eAge()>30.)return fail("trace capture timeout");
        if(!key_.valid()||!texture_.valid()||opaqueReadback_)return;
        auto* sim=authority_.traceOwner?authority_.traceOwner():nullptr;
        if(!sim||!reproPoint_||sim->hasCommandSink()||sim->tick()!=reproPoint_->tick||
           sim->stateRestoreSerial()!=reproPoint_->restoreSerial)return fail("no local repro point");
        if(!sceneContext_)return fail("missing same-frame scene");
        for(const auto& candidate:sceneContext_->candidates) {
            if(tracePick_&&candidate.entity!=*tracePick_)continue;
            const auto [x,y]=candidate.screen;
            constexpr float r=.008f;
            if(x<r||x>1-r||y<r||y>1-r)continue;
            if(!session_.beginStroke(key_,markup::Tool::Rectangle,{x-r,y-r})||
               !session_.appendPoint(key_,{x+r,y+r})||!session_.finishStroke(key_))
                return fail("mark refused");
            auto pick=markedEntity();
            if(!pick||pick->packed!=candidate.entity) {
                session_.undo(key_);
                continue;
            }
            if(!tracePick_) {
                if(!sim->traceField(Entity::fromPacked(pick->packed),"Unit","hp")) {
                    session_.undo(key_);
                    continue;
                }
                tracePick_=pick->packed;
                e2eNext(0,"local field armed");
                e2e_.frames=0;
                e2e_.resume=true;
                return;
            }
            if(!reproPoint_->causes||reproPoint_->causes->entity.packed()!=*tracePick_)
                return fail("watch lost on resume");
            session_.setComment(key_,"MARKUP local trace fixture");
            auto annotation=session_.snapshot(key_);
            includeRepro_=true;
            if(!annotation||!saveBundle(*annotation))return fail("local save failed");
            e2eLog("local trace saved");
            e2e_.on=false;
            platform::requestQuit();
            return;
        }
        fail("no matching visible entity");
    }

    // Exercise the packaged host via the same InputFlow event boundary as
    // platform input. The test process owns its temporary profile and output.
    bool hostFixture_=false;
    int hostPhase_=0,hostFrames_=0;
    double hostStart_=0,hostCpu_=0,hostGpu_=0;
    unsigned hostSamples_=0,hostGpuSamples_=0;
    markup::ViewRect hostView_{};
    std::shared_ptr<std::atomic_bool> hostImage_;

    void hostFixtureStep(gfx::Device& dev) {
        using E=platform::EventType;
        using K=platform::Key;
        const auto fail=[this](const char* reason) {
            std::fprintf(stderr,"[host-test] failed %d %s\n",hostPhase_,reason);
            hostFixture_=false;platform::requestQuit();
        };
        const auto key=[&](K k){
            platform::Event e{};e.type=E::KeyDown;e.key=k;
            const bool down=event(e);
            e.type=E::KeyUp;const bool up=event(e);
            return down&&up;
        };
        const bool remap=std::getenv("AIVERSE_MARKUP_REMAP")!=nullptr;
        const auto toggle=remap?K::F8:K::F9,clip=remap?K::F7:K::F10,close=remap?K::F6:K::Escape;
        if(!authority_.controllable())return;
        if(hostPhase_==0) {
            if(++hostFrames_<40)return;
            platform::Event focus{};focus.type=E::FocusGained;event(focus);
            if(remap&&(key(K::F9)||key(K::F10)||blocksGameplay()||clipOn_))return fail("old binding active");
            hostStart_=clipNow();hostFrames_=0;hostPhase_=1;
            return;
        }
        if(hostPhase_==1||hostPhase_==2) {
            const double seconds=clipNow()-hostStart_;
            if(++hostFrames_%10==0&&authority_.perfSnapshot) {
                if(double gpu=dev.gpuFrameMs();gpu>0){hostGpu_+=gpu;++hostGpuSamples_;}
                if(auto frame=authority_.perfSnapshot()){
                    for(const auto& item:frame->cpu)hostCpu_+=item.ms;
                    ++hostSamples_;
                }
            }
            if(seconds<(std::getenv("AIVERSE_MARKUP_MEASURE")?30.:1.))return;
            std::fprintf(stderr,"[host-test] clip=%d frames=%d seconds=%.3f frame_ms=%.3f render_cpu_ms=%.3f gpu_ms=%.3f\n",
                         int(clipOn_),hostFrames_,seconds,1000.*seconds/hostFrames_,hostSamples_?hostCpu_/hostSamples_:-1.,
                         hostGpuSamples_?hostGpu_/hostGpuSamples_:-1.);
            if(hostPhase_==1){
                if(!key(clip)||!clipOn_)return fail("clip activation");
                hostStart_=clipNow();hostFrames_=0;hostSamples_=0;hostCpu_=0;hostGpuSamples_=0;hostGpu_=0;hostPhase_=2;
                return;
            }
            if(!clip_.size()||clipPerf_.peakRingBytes>clip_.limits().maxBytes)return fail("clip retention");
            if(!key(toggle)||!blocksGameplay())return fail("pause");
            hostPhase_=3;return;
        }
        if(hostPhase_==5) {
            if(blocksGameplay()||authority_.paused()||!key(clip)||clipOn_||clip_.size())return fail("resume");
            hostPhase_=7;return;
        }
        if(hostPhase_==7){
            if(!authority_.setPaused(true)||!authority_.paused()||!key(toggle)||!blocksGameplay())
                return fail("already paused entry");
            hostPhase_=8;return;
        }
        if(hostPhase_==8){
            // Metal may need an extra submission before readback can start.
            if(!shot_&&blocksGameplay()&&!key_.valid())return;
            if(!shot_||!key(close)||blocksGameplay()||!authority_.paused()||shot_||key_.valid())
                return fail("pending close");
            hostPhase_=9;return;
        }
        if(hostPhase_==9){
            if(!key(toggle)||!blocksGameplay())return fail("reopen");
            hostPhase_=10;return;
        }
        if(hostPhase_==10){
            if(!key_.valid()||!texture_.valid()||opaqueReadback_)return;
            if(!authority_.paused()||authority_.tick()!=tick_||!session_.strokes().empty()||
               !authority_.canRefreshPresentation||!authority_.canRefreshPresentation())return fail("prior pause");
            refreshRequested_=true;hostPhase_=11;return;
        }
        if(hostPhase_==11){
            if(refreshRequested_||refreshShot_)return;
            if(!showPreview_||!previewTexture_.valid()||!previewKey_.valid()||previewKey_==key_||
               authority_.tick()!=tick_)return fail("paused refresh");
            if(!key(close)||blocksGameplay()||!authority_.paused()||!authority_.setPaused(false))
                return fail("prior pause restoration");
            std::fprintf(stderr,"[host-test] pending close, paused refresh and prior pause restored\n");
            std::fprintf(stderr,"[host-test] passed remap=%d\n",int(remap));
            hostFixture_=false;platform::requestQuit();return;
        }
        if(!key_.valid()||!texture_.valid()||!hostView_.width||opaqueReadback_)return;
        if(!authority_.paused()||authority_.tick()!=tick_)return fail("tick drift");
        if(hostPhase_==3||hostPhase_==6) {
            const auto pointer=[&](E type,double x,double y){
                platform::Event e{};e.type=type;
                e.x=float(hostView_.x+x*hostView_.width);e.y=float(hostView_.y+y*hostView_.height);
                return event(e);
            };
            if(hostPhase_==3){
                for(const auto cancel:{E::FocusLost,E::Resized}) {
                    if(!pointer(E::MouseDown,.4,.4)||!session_.activeStroke())return fail("gesture begin");
                    if(!pointer(cancel,.4,.4)||session_.activeStroke())return fail("gesture cancel");
                    pointer(E::MouseUp,.4,.4);
                    if(cancel==E::FocusLost){
                        if(!key(close)||!blocksGameplay())return fail("unfocused close");
                        pointer(E::FocusGained,.4,.4);
                    }
                }
                hostPhase_=6;return; // The next host layout reactivates drawing after resize.
            }
            if(!session_.strokes().empty()||!key(K::A))return fail("modal isolation");
            agentPanelChosen_=true;agentPanel_=false;
            constexpr double marks[][4]={{.38,.15,.48,.28},{.24,.39,.39,.24},{.58,.56,.69,.70},{.4,.4,.45,.45}};
            unsigned count=0;
            for(auto tool:{markup::Tool::Rectangle,markup::Tool::Arrow,markup::Tool::Ellipse,markup::Tool::Pen}) {
                tool_=tool;
                const auto& mark=marks[count];
                pointer(E::MouseDown,mark[0],mark[1]);
                pointer(E::MouseMove,(mark[0]+mark[2])/2,(mark[1]+mark[3])/2);
                pointer(E::MouseUp,mark[2],mark[3]);
                if(session_.strokes().size()!=++count)return fail("stroke");
            }
            if(!session_.undo(key_)||session_.strokes().size()!=3)return fail("undo");
            if(!redactions_.setTerms("private-term")||!redactions_.addRect({{.02f,.02f},{.06f,.06f}}))return fail("mask");
            if(!session_.setNote(key_,0,"Gold deposit")||!session_.setNote(key_,1,"Check the route")||
               !session_.setNote(key_,2,"Idle workers"))return fail("notes");
            std::snprintf(comment_.data(),comment_.size(),"Can these workers reach the gold deposit?");
            includeRepro_=true;
            std::fprintf(stderr,"[host-test] pixels=%ux%u requests=%llu stored=%llu discarded=%llu timeouts=%llu peak_rgba=%zu readback_ms=%.3f downscale_ms=%.3f peak_downscale_ms=%.3f\n",
                         key_.width,key_.height,(unsigned long long)clipPerf_.requested,(unsigned long long)clipPerf_.accepted,
                         (unsigned long long)clipPerf_.rejected,(unsigned long long)clipPerf_.timedOut,
                         std::size_t(clipPerf_.peakRingBytes),clipPerf_.lastReadbackMs,clipPerf_.lastDownscaleMs,clipPerf_.peakDownscaleMs);
            hostImage_=std::make_shared<std::atomic_bool>(false);
            dev.captureNextFrame([ready=hostImage_](int w,int h,std::vector<std::uint8_t> pixels){
                std::vector<std::uint8_t> png;
                if(w>0&&h>0&&render::cameraEncodePngRgba8(w,h,pixels,png)){
                    std::ofstream out(std::filesystem::path(platform::userDataDir())/"markup-overlay.png",std::ios::binary);
                    out.write(reinterpret_cast<const char*>(png.data()),std::streamsize(png.size()));out.close();
                    *ready=bool(out);
                }
            });
            hostPhase_=4;return;
        }
        if(!*hostImage_)return;
        const auto live=key_;
        if(!clip_.at(0)->tick)return fail("missing clip tick");
        selectClipFrame(dev,0);
        if(clipIndex_!=0||!session_.strokes().empty()||!session_.comment().empty()||includeRepro_||
           !redactions_.rects().empty()||redactions_.terms().size()!=1)return fail("history isolation");
        if(!session_.beginStroke(key_,markup::Tool::Rectangle,{.4f,.4f})||
           !session_.appendPoint(key_,{.5f,.5f})||!session_.finishStroke(key_)||
           !session_.setComment(key_,"private-term"))return fail("clip annotation");
        const auto draft=session_.snapshot(key_);
        if(!draft||!saveBundle(*draft))return fail("clip export");
        selectClipFrame(dev,-1);
        if(key_!=live||clipIndex_!=-1||!session_.strokes().empty()||authority_.tick()!=tick_)return fail("live restoration");
        if(!key(close)||blocksGameplay())return fail("close");
        hostPhase_=5;
    }
