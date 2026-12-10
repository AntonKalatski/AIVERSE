#include "apps/studio-native/StudioMarkupObjectTransaction.h"
#include <cstdlib>
#include <iostream>

using namespace aiverse::livepatch;
using namespace aiverse::studio;
using aiverse::markup::FrameKey;
static unsigned count=0;
static void check(bool result) {
    if(!result){std::cerr<<"Object transaction check "<<count+1<<" failed\n";std::abort();}
    ++count;
}
struct FakeOwner final:Adapter {
    StudioMarkupStateStamp stamp{10,3};
    Mutation publishResult=Mutation::Done,rollbackResult=Mutation::Done;
    bool corruptRestore=false,skipLog=false;
    struct Prepared final:PreparedPatch {
        FakeOwner& owner;
        StudioMarkupStateStamp before,after{};
        explicit Prepared(FakeOwner& o):owner(o),before(o.stamp){}
        Mutation publish()noexcept override {
            if(owner.publishResult!=Mutation::Done)return owner.publishResult;
            owner.stamp.checksum+=1;
            if(!owner.skipLog)++owner.stamp.executedCommands;
            after=owner.stamp;return Mutation::Done;
        }
        Mutation rollback()noexcept override {
            if(owner.rollbackResult!=Mutation::Done)return owner.rollbackResult;
            if(owner.stamp!=after)return Mutation::Unchanged;
            owner.stamp=before;
            if(owner.corruptRestore)++owner.stamp.checksum;
            return Mutation::Done;
        }
    };
    bool supports(Kind kind,std::string_view target)const noexcept override {
        return kind==Kind::Object&&target=="entity:7:9";
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope&,std::span<const std::uint8_t>)override {
        return std::make_unique<Prepared>(*this);
    }
};
int main(){
    const Scope scope{std::string(40,'a'),std::string(64,'b'),std::string(32,'c'),4};
    const Barrier b{scope,120,true,true,true};
    const FrameKey first{4,12,8,4},next{4,13,8,4},restored{4,14,8,4};
    const auto packed=(std::uint64_t(9)<<32)|7;
    const auto ref=std::to_string(packed);
    StudioMarkupInspectorGate gate(first);
    check(gate.offer(packed,2,false,true));
    const std::string payload=R"({"ops":[{"op":"set","component":"Transform","field":"yaw","value":0.5}]})";
    auto proposal=createLocalProposal(scope,0,120,Kind::Object,"entity:7:9",payload);
    check(proposal&&validEnvelope(proposal->envelope));
    LocalVerifier verifier(*proposal);
    check(verifier.verify(proposal->envelope,proposal->payload));
    auto altered=proposal->envelope;++altered.tick;
    check(!verifier.verify(altered,proposal->payload));
    altered=proposal->envelope;altered.target="entity:8:9";
    check(!verifier.verify(altered,proposal->payload));
    altered=proposal->envelope;++altered.baseRevision;
    check(!verifier.verify(altered,proposal->payload));
    altered=proposal->envelope;altered.scope.runtimeEpoch++;
    check(!verifier.verify(altered,proposal->payload));
    auto bytes=proposal->payload;bytes[0]^=1;
    check(!verifier.verify(proposal->envelope,bytes));
    auto tampered=*proposal;tampered.payload=bytes;
    LocalVerifier tamperedVerifier(tampered);
    check(!tamperedVerifier.verify(tampered.envelope,tampered.payload));
    check(!createLocalProposal({},0,120,Kind::Object,"entity:7:9",payload));
    check(!createLocalProposal(scope,0,120,Kind::Object,"../file",payload));
    FakeOwner owner;
    const StudioMarkupObjectTransaction::ReadState read=[&]{return std::optional(owner.stamp);};
    StudioMarkupObjectTransaction tx;
    using Receipt=StudioMarkupObjectTransaction::PresentationReceipt;
    const auto readback=[&](FrameKey frame){
        Receipt receipt;
        const auto r=tx.presentationVerified(b,frame,read,receipt);
        return r==Result::Ok?tx.verifiedReadback(b,receipt,frame,read):r;
    };
    auto unsafe=b;unsafe.localAuthority=false;
    check(tx.open(unsafe,first)==Result::UnsafeBarrier);
    check(tx.open(b,{5,12,8,4})==Result::WrongScope);
    check(tx.open(b,first)==Result::Ok);
    check(tx.stage(b,first,gate,"7",payload,owner,read)==Result::InvalidPatch);
    check(tx.stage(b,next,gate,ref,payload,owner,read)==Result::WrongPhase);
    check(tx.stage(b,first,gate,ref,payload,owner,read)==Result::Ok&&!tx.resumeAllowed());
    auto id=std::string(tx.patchId());
    auto stale=b;++stale.tick;
    check(tx.preview(stale,id,first,read)==Result::StaleTick);
    check(tx.preview(b,"wrong",first,read)==Result::WrongPatch);
    ++owner.stamp.checksum;
    check(tx.preview(b,id,first,read)==Result::StaleRevision);
    --owner.stamp.checksum;
    check(tx.preview(b,id,first,read)==Result::Ok);
    check(owner.stamp==StudioMarkupStateStamp{11,4});
    check(tx.accept(b,id,next,read)==Result::WrongPhase&&!tx.resumeAllowed());
    check(tx.close(b)==Result::WrongPhase);
    check(readback(first)==Result::InvalidPatch);
    check(readback({4,13,4,8})==Result::InvalidPatch);
    ++owner.stamp.checksum;
    check(readback(next)==Result::StaleRevision);
    --owner.stamp.checksum;
    check(readback(next)==Result::Ok);
    ++owner.stamp.executedCommands;
    check(tx.accept(b,id,next,read)==Result::StaleRevision);
    --owner.stamp.executedCommands;
    check(tx.accept(b,id,first,read)==Result::WrongPhase);
    check(!tx.outcome());
    check(tx.accept(b,id,next,read)==Result::Ok&&tx.resumeAllowed());
    check(tx.outcome()&&tx.outcome()->valid()&&tx.outcome()->kind==StudioMarkupObjectOutcome::Kind::Accepted);
    check(tx.outcome()->id()==id&&tx.outcome()->beforeFrame==first&&tx.outcome()->finalFrame==next);
    check(tx.outcome()->before==StudioMarkupStateStamp{10,3}&&tx.outcome()->final==StudioMarkupStateStamp{11,4}&&tx.outcome()->tick==120);
    check(tx.close(b)==Result::Ok);
    check(tx.outcome()&&tx.outcome()->valid());
    check(owner.stamp==StudioMarkupStateStamp{11,4});
    check(tx.open(b,first)==Result::Ok);
    check(tx.stage(b,first,gate,ref,payload,owner,read)==Result::Ok);
    id=std::string(tx.patchId());
    check(tx.preview(b,id,first,read)==Result::Ok);
    Receipt latePreview;
    check(tx.presentationVerified(b,next,read,latePreview)==Result::Ok);
    check(tx.verifiedReadback(b,latePreview,restored,read)==Result::InvalidPatch);
    check(!tx.outcome());
    check(tx.rollback(b,id,read)==Result::Ok);
    check(!tx.outcome());
    check(tx.verifiedReadback(b,latePreview,next,read)==Result::StaleRevision);
    check(!tx.outcome());
    check(!tx.resumeAllowed());
    check(owner.stamp==StudioMarkupStateStamp{11,4});
    check(tx.rollbackRefreshPending()&&!tx.resumeAllowed());
    check(tx.close(b)==Result::WrongPhase);
    check(readback(first)==Result::InvalidPatch);
    Receipt rollbackReceipt;
    check(tx.presentationVerified(b,restored,read,rollbackReceipt)==Result::Ok);
    auto wrongReceipt=rollbackReceipt;wrongReceipt.patchId="previous";
    check(tx.verifiedReadback(b,wrongReceipt,restored,read)==Result::WrongPatch);
    ++owner.stamp.checksum;
    check(tx.verifiedReadback(b,rollbackReceipt,restored,read)==Result::StaleRevision);
    --owner.stamp.checksum;
    check(!tx.outcome());
    check(tx.verifiedReadback(b,rollbackReceipt,restored,read)==Result::Ok&&tx.resumeAllowed());
    check(tx.outcome()&&tx.outcome()->valid()&&tx.outcome()->kind==StudioMarkupObjectOutcome::Kind::RolledBack);
    check(tx.outcome()->id()==id&&tx.outcome()->beforeFrame==first&&tx.outcome()->finalFrame==restored);
    check(tx.outcome()->before==StudioMarkupStateStamp{11,4}&&tx.outcome()->final==tx.outcome()->before);
    check(tx.close(b)==Result::Ok);
    check(tx.outcome()&&tx.outcome()->valid());
    check(tx.open(b,first)==Result::Ok);
    check(tx.stage(b,first,gate,ref,payload,owner,read)==Result::Ok);
    id=std::string(tx.patchId());
    owner.skipLog=true;
    check(tx.preview(b,id,first,read)==Result::RecoveryRequired&&!tx.resumeAllowed());
    check(readback(next)==Result::StaleRevision);
    check(tx.rollback(b,id,read)==Result::Ok);
    check(readback(next)==Result::Ok);
    check(tx.close(b)==Result::Ok);
    owner.skipLog=false;
    check(tx.open(b,first)==Result::Ok);
    check(tx.stage(b,first,gate,ref,payload,owner,read)==Result::Ok);
    id=std::string(tx.patchId());
    check(tx.preview(b,id,first,read)==Result::Ok);
    owner.corruptRestore=true;
    check(tx.rollback(b,id,read)==Result::RecoveryRequired&&!tx.resumeAllowed());
    check(tx.phase()==Phase::RecoveryRequired);
    check(!tx.outcome());
    check(tx.close(b)==Result::RecoveryRequired);
    tx.ownerResetConfirmed();
    check(tx.resumeAllowed()&&tx.phase()==Phase::Idle);
    check(!tx.outcome());
    std::cout<<"MARKUP Object transaction: "<<count<<" checks passed\n";
}
