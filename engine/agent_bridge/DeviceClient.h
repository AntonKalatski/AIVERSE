#pragma once
// Universal Debug-only client using the existing platform HTTPS transport.
// No game authority or automatic application of downloaded proposals.
#if (!defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)) && defined(AIVERSE_BRIDGE_ORIGIN)
#include "engine/data/Json.h"
#include "engine/livepatch/LivePatchSession.h"
#include "ProposalAuth.h"
#include "engine/pack/http/HttpRequest.h"
#include "engine/pack/Sha256.h"
#include "engine/meta/Encoding.h"
#include "engine/markup/MarkupSession.h"
#include <cctype>
#include <chrono>
#include <functional>
#include <optional>
#include <string_view>
#include <mutex>
#include <memory>
#include <stdexcept>

namespace aiverse::agent_bridge {
class DeviceClient {
    enum class Op { Pair, Feedback, Poll, Proposal, Receipt, Relaunch, LocalPatch, PatchState, Module };
    struct Reply {
        std::mutex lock;
        bool done=false;
        pack::HttpReply result;
    };
public:
    // livepatch-web-code (4.2.0): a host that loads WebAssembly side modules (web Debug dynamic flavour) sets a sink.
    // A code:<id> proposal naming {"code":"<sha256>"} is then held until the module bytes of exactly that hash came
    // from the bridge (/v1/module) and the sink staged them (engine/game/NativeHotReload.h stageNativeCode); only then
    // is the proposal shown. Without a sink nothing is fetched (desktop builds read their own build folder).
    using CodeSink=std::function<bool(const std::string& id,const std::string& sha256,const std::string& bytes,std::string* why)>;
    void setCodeSink(CodeSink sink){codeSink_=std::move(sink);}
    bool paired()const noexcept{return !token_.empty();}
    // Auto-pairing (docs/agent-bridge.md "Pairing without typing a code"): the host keeps the device
    // session of a Debug build in its private user data and restores it on the next launch.
    const std::string& session()const noexcept{return session_;}
    const std::string& deviceToken()const noexcept{return token_;}
    std::int64_t expires()const noexcept{return expires_;}
    bool restore(const std::string& session,const std::string& token,std::int64_t expires) {
        if(paired()||busy()||!livepatch::hexId(session,32)||!livepatch::hexId(token,64)||expires<=0)return false;
        session_=session;token_=token;expires_=expires;authRejected_=false;
        status_="Paired (restored). Mark the frame, write what is wrong, then Send to Agent.";
        return true;
    }
    // The bridge refused the device token (session replaced, expired or bridge reset): the host forgets it.
    bool takeAuthRejected()noexcept{return std::exchange(authRejected_,false);}
    // Bridge origin: the one built in (--bridge-origin), editable before pairing when the computer's LAN
    // address changed. HTTPS only, no path; the TLS trust (Debug-only pinned CA) is unchanged.
    const std::string& origin()const noexcept{return origin_;}
    static bool validOrigin(std::string_view o) {
        constexpr std::string_view scheme="https://";
        if(o.size()<=scheme.size()||o.size()>253||o.substr(0,scheme.size())!=scheme)return false;
        const auto rest=o.substr(scheme.size());
        if(!std::isalnum(static_cast<unsigned char>(rest.front())))return false;
        std::size_t colon=std::string_view::npos;
        for(std::size_t i=0;i<rest.size();++i) {
            const char c=rest[i];
            if(c==':'){if(colon!=std::string_view::npos)return false;colon=i;continue;}
            if(colon!=std::string_view::npos){if(c<'0'||c>'9')return false;continue;}
            if(!std::isalnum(static_cast<unsigned char>(c))&&c!='.'&&c!='-')return false;
        }
        return colon==std::string_view::npos||(rest.size()-colon-1>=1&&rest.size()-colon-1<=5);
    }
    bool setOrigin(std::string o) {
        while(!o.empty()&&(o.back()=='/'||o.back()==' '))o.pop_back();
        if(paired()||busy()||!validOrigin(o))return false;
        origin_=std::move(o);return true;
    }
    // Short code typed on the device ("ABCD-2345", case/spaces/dashes ignored) or a legacy 32-hex code.
    static std::optional<std::string> pairingCode(std::string_view typed) {
        if(livepatch::hexId(std::string(typed),32))return std::string(typed);
        std::string code;
        for(char c:typed) {
            if(c==' '||c=='-')continue;
            if(c>='a'&&c<='z')c=char(c-'a'+'A');
            if(std::string_view("ABCDEFGHJKMNPQRSTUVWXYZ23456789").find(c)==std::string_view::npos)return std::nullopt;
            code+=c;
            if(code.size()>8)return std::nullopt;
        }
        if(code.size()!=8)return std::nullopt;
        return code;
    }
    // One-line help shown on the device when the last request did not reach the bridge or was refused.
    const std::string& hint()const noexcept{return hint_;}
    // Agent's short reply sent with the current proposal (display only; not part of the authenticated envelope).
    const std::string& proposalNote()const noexcept{return proposalNote_;}
    // Seconds since the last feedback was accepted by the bridge (0 when none).
    long long secondsSinceSend()const {
        if(lastFeedback_.empty())return 0;
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now()-sentAt_).count();
    }
    bool busy()const noexcept{return bool(reply_);}
    const std::string& status()const noexcept{return status_;}
    std::size_t queued()const noexcept{return queued_;}
    bool proposalReady()const noexcept{return proposal_.has_value();}
    std::optional<livepatch::Kind> proposalKind()const noexcept {
        return proposal_?std::optional<livepatch::Kind>(proposal_->envelope.kind):std::nullopt;
    }
    std::string proposalId()const {return proposal_?proposal_->envelope.patchId:std::string{};}
    // Stage 36: owner choices offered with this proposal ("preview", "relaunch"); empty = apply as before.
    std::vector<std::string> proposalOptions()const {return proposal_?proposal_->options:std::vector<std::string>{};}
    bool offers(std::string_view option)const {
        if(!proposal_)return false;
        for(const auto& o:proposal_->options)if(o==option)return true;
        return false;
    }
    const livepatch::Envelope* proposalEnvelope()const noexcept{return proposal_?&proposal_->envelope:nullptr;}
    const std::vector<std::uint8_t>* proposalPayload()const noexcept{return proposal_?&proposal_->payload:nullptr;}
    // "Rebuild and check from the same tick": upload the relaunch bundle (engine/livepatch/Relaunch.h) of the
    // current proposal; on success the terminal receipt "relaunch" (option relaunch) is queued.
    bool uploadRelaunch(const std::string& bundle) {
        constexpr std::size_t maxBundle=7u+4u+512u*1024u+15u*1024u*1024u;
        if(!paired()||busy()||receiptPending()||!offers("relaunch")||bundle.empty()||bundle.size()>maxBundle)return false;
        Json j=Json::object();j.set("patch_id",Json::string(proposal_->envelope.patchId));
        j.set("bundle",Json::string(meta::enc::base64(reinterpret_cast<const std::uint8_t*>(bundle.data()),bundle.size())));
        expectedPatch_=proposal_->envelope.patchId;
        return request(Op::Relaunch,"/v1/relaunch",j);
    }
    livepatch::Scope scope(std::uint64_t epoch)const {return {AIVERSE_BRIDGE_BUILD,AIVERSE_BRIDGE_PROJECT,session_,epoch};}
    livepatch::Result stageProposal(livepatch::Session& session,const livepatch::Barrier& barrier,livepatch::Adapter& adapter) {
        if(!proposal_||barrier.scope!=scope(barrier.scope.runtimeEpoch)||proposal_->feedback!=lastFeedback_)
            return livepatch::Result::Unauthorized;
        ProposalVerifier verifier(*proposal_,token_);
        return session.stage(barrier,proposal_->envelope,proposal_->payload,verifier,adapter);
    }
    void finishProposal(std::string id,std::string status,std::string option={},std::string receipt={}) {
        proposal_.reset();proposalDescription_.clear();queuedId_.clear();queued_=0;
        // Retry terminal receipt on subsequent update; no simulation mutation
        // depends on network success. Receipt is only device-reported evidence.
        Json j=Json::object();j.set("patch_id",Json::string(std::move(id)));
        j.set("status",Json::string(std::move(status)));j.set("receipt",Json::string(receipt.empty()?std::string("Local LivePatch transaction resolved"):std::move(receipt)));
        if(!option.empty())j.set("option",Json::string(std::move(option)));
        pendingReceipt_=std::move(j);nextReceipt_={};
    }
    bool receiptPending()const noexcept{return pendingReceipt_.has_value();}
    // Stage 36b: a patch the developer authored in MARKUP joins the bridge history (/v1/local-patch, origin local)
    // under the last feedback sent. Queued and retried like receipts; nothing depends on network success.
    bool recordLocalPatch(const livepatch::Envelope& e,const std::vector<std::uint8_t>& payload,std::string status) {
        if(!paired()||lastFeedback_.empty()||payload.empty()||payload.size()>livepatch::Session::MaxPayload||
           pendingLocal_.size()>=16||(status!="accepted"&&status!="rolled_back"&&status!="failed"))return false;
        Json j=Json::object();
        j.set("feedback_id",Json::string(lastFeedback_));j.set("patch_id",Json::string(e.patchId));
        j.set("kind",Json::string(std::string(kindName(e.kind))));j.set("target",Json::string(e.target));
        j.set("payload",Json::string(meta::enc::base64(payload.data(),payload.size())));
        j.set("status",Json::string(std::move(status)));j.set("receipt",Json::string("Developer edit resolved in MARKUP"));
        pendingLocal_.push_back(std::move(j));
        return true;
    }
    // Read-only, explicit history lookup. This is intentionally independent
    // of the current frame: the bridge scopes the patch to the paired session.
    // Never use this reply as local transaction authorization.
    bool fetchPatchState(const std::string& id) {
        if(!paired()||busy()||receiptPending()||!pendingLocal_.empty()||!livepatch::hexId(id,32))return false;
        patchState_.reset();patchStateId_=id;
        Json j=Json::object();j.set("patch_id",Json::string(id));
        return request(Op::PatchState,"/v1/patch-state",j);
    }
    const Json* patchStateFor(const std::string& id)const noexcept {
        return patchState_&&patchStateId_==id?&*patchState_:nullptr;
    }
    const std::string& proposalDescription()const noexcept{return proposalDescription_;}
    const std::string& lastFeedback()const noexcept{return lastFeedback_;}
    bool pair(std::string typed) {
        auto code=pairingCode(typed);
        if(paired()||busy()||!code)return false;
        Json j=Json::object();j.set("code",Json::string(std::move(*code)));
        j.set("build",Json::string(AIVERSE_BRIDGE_BUILD));
        j.set("project",Json::string(AIVERSE_BRIDGE_PROJECT));
        return request(Op::Pair,"/v1/pair",j);
    }
    void disconnect() {
        // Drop the UI's reference only. The worker owns its result; late
        // callbacks cannot pair or mutate this replacement local session.
        reply_.reset();token_.clear();session_.clear();lastFeedback_.clear();
        queued_=0;proposal_.reset();heldProposal_.reset();pendingReceipt_.reset();pendingLocal_.clear();proposalDescription_.clear();proposalNote_.clear();queuedId_.clear();hint_.clear();
        patchState_.reset();patchStateId_.clear();
        status_="Disconnected. Pair again with a new code (run_bridge.py pair).";
    }
    bool send(markup::FrameKey key,std::uint64_t tick,const std::string& task,
              const std::vector<std::uint8_t>& original,const std::vector<std::uint8_t>& marked) {
        constexpr std::size_t maxImage=8u*1024u*1024u;
        if(!paired()||busy()||receiptPending()||!key.valid()||key.epoch>INT64_MAX||key.serial>INT64_MAX||
           tick>INT64_MAX||task.empty()||task.size()>128u*1024u||original.empty()||marked.empty()||
           original.size()>maxImage||marked.size()>maxImage)return false;
        // Deterministic retry ID: digest of exact frame and payload in this
        // paired session. Server checks duplicate contents independently.
        Json j=Json::object();
        j.set("epoch",Json::number(int64_t(key.epoch)));j.set("serial",Json::number(int64_t(key.serial)));
        j.set("tick",Json::number(int64_t(tick)));
        // No real LivePatch owner bound yet; revision zero is the sole
        // supported scope. Do not fetch/apply proposals as native code.
        j.set("revision",Json::number(int64_t(0)));j.set("task",Json::string(task));
        j.set("original",Json::string(meta::enc::base64(original.data(),original.size())));
        j.set("marked",Json::string(meta::enc::base64(marked.data(),marked.size())));
        const auto text=j.dump(-1);
        pack::Sha256 hash;hash.update(session_.data(),session_.size());hash.update(text.data(),text.size());
        const auto bytes=hash.finish();
        expectedFeedback_=pack::toHex(bytes.data(),16);
        j.set("feedback_id",Json::string(expectedFeedback_));
        sentKey_=key;sentTick_=tick;proposal_.reset();queuedId_.clear();queued_=0;lastFeedback_.clear();
        return request(Op::Feedback,"/v1/feedback",j);
    }
    void forgetFrame() {
        sentKey_={};sentTick_=0;queued_=0;queuedId_.clear();proposal_.reset();proposalDescription_.clear();proposalNote_.clear();
    }
    bool fetchProposal(markup::FrameKey key,std::optional<std::uint64_t> tick) {
        if(!paired()||busy()||receiptPending()||queuedId_.empty()||!sameFeedback(key,tick))return false;
        Json j=Json::object();j.set("patch_id",Json::string(queuedId_));
        expectedPatch_=queuedId_;
        return request(Op::Proposal,"/v1/patch",j);
    }
    void update(markup::FrameKey current,std::optional<std::uint64_t> tick) {
        if(!sameFeedback(current,tick)) {
            proposal_.reset();heldProposal_.reset();proposalDescription_.clear();proposalNote_.clear();queued_=0;queuedId_.clear();
        }
        if(reply_) {
            pack::HttpReply r;
            {
                std::lock_guard guard(reply_->lock);
                if(!reply_->done)return;
                r=std::move(reply_->result);
            }
            reply_.reset();
            if(r.status!=200) {
                explainFailure(r);
                // Session may have expired/revoked; user explicitly disconnects.
            }else try{
                hint_.clear();
                const Json result=Json::parse(r.body);
                if(op_==Op::Pair) {
                    const auto id=result.getStr("session"),token=result.getStr("device_token");
                    if(!livepatch::hexId(id,32)||!livepatch::hexId(token,64)||
                       result.getStr("build")!=AIVERSE_BRIDGE_BUILD||
                       result.getStr("project")!=AIVERSE_BRIDGE_PROJECT||
                       result.getInt("expires",0)<=0)throw std::runtime_error("scope");
                    session_=id;token_=token;expires_=result.getInt("expires",0);
                    status_="Paired. Mark the frame, write what is wrong, then Send to Agent.";
                } else if(op_==Op::Feedback) {
                    if(result.getStr("feedback_id")!=expectedFeedback_)throw std::runtime_error("receipt");
                    lastFeedback_=expectedFeedback_;sentAt_=std::chrono::steady_clock::now();
                    status_="Sent to the agent. Waiting for its reply (proposals appear here).";
                } else if(op_==Op::Receipt) {
                    if(!pendingReceipt_||result.getStr("patch_id")!=pendingReceipt_->getStr("patch_id")||
                       result.getStr("status")!=pendingReceipt_->getStr("status"))throw std::runtime_error("receipt");
                    status_="Result \""+pendingReceipt_->getStr("status")+"\" recorded on the bridge; the agent can see it.";
                    pendingReceipt_.reset();
                } else if(op_==Op::LocalPatch) {
                    if(pendingLocal_.empty()||result.getStr("patch_id")!=pendingLocal_.front().getStr("patch_id"))
                        throw std::runtime_error("local patch");
                    pendingLocal_.erase(pendingLocal_.begin());status_="Developer edit recorded in bridge history.";
                } else if(op_==Op::PatchState) {
                    if(!result.isObject()||result.getStr("patch_id")!=patchStateId_||
                       !result["carry_over"].isObject())throw std::runtime_error("patch state");
                    patchState_=result;
                    status_="Bridge history refreshed (read only).";
                } else if(op_==Op::Relaunch) {
                    if(!proposal_||result.getStr("patch_id")!=expectedPatch_||proposal_->envelope.patchId!=expectedPatch_)
                        throw std::runtime_error("relaunch");
                    finishProposal(expectedPatch_,"relaunch","relaunch");
                    status_="Relaunch bundle uploaded. The agent rebuilds and redeploys; the new build resumes paused at this tick.";
                } else if(op_==Op::Module) {
                    if(!heldProposal_||result.getStr("patch_id")!=heldProposal_->envelope.patchId||
                       result.getStr("sha256")!=heldSha_)throw std::runtime_error("module");
                    const auto encoded=result.getStr("module");
                    auto bytes=meta::enc::unbase64(encoded);
                    std::string why="empty module";
                    const auto target=heldProposal_->envelope.target;
                    const bool staged=bytes&&!bytes->empty()&&codeSink_&&
                        codeSink_(target.substr(5),heldSha_,std::string(bytes->begin(),bytes->end()),&why);
                    auto held=std::move(*heldProposal_);heldProposal_.reset();
                    if(!staged) {
                        proposal_=std::move(held);
                        finishProposal(expectedPatch_,"failed",{},"web module refused: "+why);
                        status_="The agent's module was refused ("+why+"); nothing changed.";
                    } else {
                        proposal_=std::move(held);
                        status_="Agent proposal received (module "+heldSha_.substr(0,12)+" loaded from the bridge): preview it, then accept or roll back.";
                    }
                } else if(op_==Op::Poll) {
                    if(!result.isArray()||result.size()>128)throw std::runtime_error("queue");
                    queued_=0;queuedId_.clear();
                    if(sameFeedback(current,tick))
                        for(const auto& item:result.items())
                            if(item.getStr("feedback")==lastFeedback_&&!lastFeedback_.empty()&&
                               item.getStr("status")=="queued"&&livepatch::hexId(item.getStr("id"),32)) {
                                ++queued_;
                                if(queuedId_.empty())queuedId_=item.getStr("id");
                            }
                } else {
                    if(!sameFeedback(current,tick))throw std::runtime_error("stale frame");
                    const auto& env=result["envelope"];
                    const auto& scope=env["scope"];
                    if(result.getStr("feedback_id")!=lastFeedback_||
                       result.getStr("status")!="proposal_only"||!result.getBool("requires_local_approval")||
                       scope.getStr("buildSha")!=AIVERSE_BRIDGE_BUILD||
                       scope.getStr("projectHash")!=AIVERSE_BRIDGE_PROJECT||
                       scope.getStr("sessionId")!=session_||
                       scope.getInt("runtimeEpoch",-1)!=int64_t(current.epoch)||
                       env.getInt("tick",-1)!=int64_t(*tick)||env.getInt("baseRevision",-1)!=0||
                       env.getStr("patchId")!=expectedPatch_||
                       !livepatch::logicalTarget(env.getStr("target"))||
                       !livepatch::hexId(env.getStr("payloadSha256"),64))throw std::runtime_error("scope");
                    const auto kind=parseKind(env.getStr("kind"));
                    if(!kind)throw std::runtime_error("kind");
                    const auto encoded=result.getStr("payload");
                    if(encoded.empty()||encoded.size()>((livepatch::Session::MaxPayload+2)/3)*4)
                        throw std::runtime_error("size");
                    auto bytes=meta::enc::unbase64(encoded);
                    if(!bytes||bytes->empty()||bytes->size()>livepatch::Session::MaxPayload)
                        throw std::runtime_error("payload");
                    const auto expires=result.getInt("expires",0);
                    const auto now=std::time(nullptr);
                    if(expires<=0||now<=0)throw std::runtime_error("clock");
                    std::vector<std::string> options;
                    if(!result["options"].isNull()) {
                        if(!result["options"].isArray()||result["options"].size()>2)throw std::runtime_error("options");
                        for(const auto& o:result["options"].items())options.push_back(o.str());
                        if(!validOptions(options))throw std::runtime_error("options");
                    }
                    AuthenticatedProposal p{
                        {this->scope(current.epoch),expectedPatch_,env.getStr("payloadSha256"),
                         0,*tick,*kind,env.getStr("target")},
                        lastFeedback_,result.getStr("mac"),std::uint64_t(expires),std::move(*bytes),std::move(options)};
                    if(!verifyProposal(p,token_,std::uint64_t(now)))throw std::runtime_error("authentication");
                    proposalNote_.clear();
                    for(char c:result.getStr("note").substr(0,1024))
                        proposalNote_+=(static_cast<unsigned char>(c)<32&&c!='\n')?' ':c;
                    proposalDescription_=std::string(kindName(*kind))+" / "+p.envelope.target+
                        (p.options.empty()?std::string():" (choose: check now / rebuild from this tick)");
                    if(codeSink_&&p.envelope.kind==livepatch::Kind::Logic&&p.envelope.target.starts_with("code:")) {
                        std::string sha;
                        try{sha=Json::parse(std::string(p.payload.begin(),p.payload.end())).getStr("code");}catch(...){}
                        if(livepatch::hexId(sha,64)) {
                            // Fetch exactly this hash; the proposal becomes visible after the sink staged it.
                            heldSha_=sha;heldProposal_=std::move(p);
                            Json m=Json::object();m.set("patch_id",Json::string(expectedPatch_));m.set("sha256",Json::string(sha));
                            reply_.reset();
                            request(Op::Module,"/v1/module",m);
                            status_="Agent proposal received; loading its module from the bridge...";
                            return;
                        }
                    }
                    proposal_=std::move(p);
                    status_="Agent proposal received: preview it, then accept or roll back.";
                }
            }catch(...) {status_="Invalid bridge reply; no changes applied.";}
        }
        const auto now=std::chrono::steady_clock::now();
        if(paired()&&pendingReceipt_&&!busy()&&now>=nextReceipt_) {
            nextReceipt_=now+std::chrono::seconds(5);
            request(Op::Receipt,"/v1/receipt",*pendingReceipt_);
            return;
        }
        if(paired()&&!pendingLocal_.empty()&&!busy()&&now>=nextLocal_) {
            nextLocal_=now+std::chrono::seconds(5);
            request(Op::LocalPatch,"/v1/local-patch",pendingLocal_.front());
            return;
        }
        if(paired()&&sameFeedback(current,tick)&&!lastFeedback_.empty()&&!busy()&&!pendingReceipt_&&!proposal_&&now>=nextPoll_) {
            nextPoll_=now+std::chrono::seconds(5);
            request(Op::Poll,"/v1/patches",Json::object());
        }
    }
private:
    bool sameFeedback(markup::FrameKey current,std::optional<std::uint64_t> tick)const noexcept {
        return current.valid()&&current==sentKey_&&tick&&*tick==sentTick_;
    }
    bool request(Op op,const char* route,const Json& data) {
        if(busy())return false;
        pack::HttpCall call;
        call.method="POST";call.url=origin_+route;
        call.headers.emplace_back("Content-Type","application/json");
        if(op!=Op::Pair)call.headers.emplace_back("Authorization","Bearer "+token_);
        call.body=data.dump(-1);call.timeoutMs=op==Op::Relaunch||op==Op::Module?120000:15000;
        call.forbidRedirects=true;call.maxReplyBytes=op==Op::Proposal||op==Op::Module?24u*1024u*1024u:2u*1024u*1024u;
        auto slot=std::make_shared<Reply>();
        if(!pack::httpRequest(call,[slot](pack::HttpReply result){
            std::lock_guard guard(slot->lock);
            slot->result=std::move(result);slot->done=true;
        })) {status_="HTTPS unavailable.";return false;}
        reply_=std::move(slot);op_=op;
        if(op!=Op::Poll)status_="Sending request...";
        return true;
    }
    void explainFailure(const pack::HttpReply& r) {
        const std::string e=r.error;
        const auto has=[&](const char* w){return e.find(w)!=std::string::npos;};
        if(r.status==0&&(has("ertif")||has("SSL")||has("TLS")||has("trust")||has("andshake")||has("CertPath"))) {
            status_="Certificate refused by the device.";
            hint_="This build does not trust the bridge certificate. Rebuild the Debug app with run_bridge.py build-args "
                  "(it pins this computer's local CA), or restart the bridge if its certificate was regenerated.";
        } else if(r.status==0) {
            status_=r.timeout?"Bridge did not answer in time.":"Cannot reach the bridge.";
            hint_="Check: the bridge is running on the computer (start-bridge) and the computer is awake; the phone is on the "
                  "same Wi-Fi/LAN (not mobile data, guest Wi-Fi, a network with client isolation or a VPN); the address "
                  +origin_+" is the computer's current one; its firewall allows that port.";
        } else if(r.status==429) {
            status_="Too many attempts; the bridge asks to wait.";
            hint_="Wait a few minutes, then try again with a new code (run_bridge.py pair).";
        } else if(op_==Op::Pair) {
            status_="Pairing refused.";
            hint_="The code is wrong, expired (5 minutes) or already used, or this app was built for another engine "
                  "build/project. Get a new code with run_bridge.py pair; rebuild with run_bridge.py build-args if it persists.";
        } else if(r.status==413) {
            status_="Too large for the bridge.";hint_="Use fewer or smaller marks/images.";
        } else {
            if(r.status==401||r.status==403)authRejected_=true;
            status_="Bridge refused the request.";
            hint_="The development session may have expired or the bridge restarted: Disconnect and pair again.";
        }
    }
    Op op_=Op::Pair;
    std::int64_t expires_=0;
    bool authRejected_=false;
    std::string origin_=AIVERSE_BRIDGE_ORIGIN,hint_,proposalNote_;
    std::chrono::steady_clock::time_point sentAt_{};
    std::shared_ptr<Reply> reply_;
    std::string session_,token_,status_="Not paired.",expectedFeedback_,lastFeedback_;
    std::size_t queued_=0;
    markup::FrameKey sentKey_{};
    std::uint64_t sentTick_=0;
    std::string queuedId_,expectedPatch_,proposalDescription_;
    std::optional<AuthenticatedProposal> proposal_,heldProposal_;
    std::string heldSha_;
    CodeSink codeSink_;
    std::optional<Json> pendingReceipt_,patchState_;
    std::string patchStateId_;
    std::vector<Json> pendingLocal_;
    std::chrono::steady_clock::time_point nextLocal_{};
    std::chrono::steady_clock::time_point nextReceipt_{};
    std::chrono::steady_clock::time_point nextPoll_{};
};
} // namespace aiverse::agent_bridge
#endif
