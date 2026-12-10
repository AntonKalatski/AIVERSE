#include "apps/studio-native/StudioMarkupObjectOutcome.h"
#include <cstdlib>
#include <iostream>
#include <type_traits>
using aiverse::studio::StudioMarkupObjectOutcome;
static_assert(std::is_trivially_copyable_v<StudioMarkupObjectOutcome>);
int main(){
    unsigned count=0;
    const auto check=[&](bool ok){if(!ok)std::abort();++count;};
    StudioMarkupObjectOutcome receipt;
    check(!receipt.valid());
    receipt.patchId.fill('a');receipt.beforeFrame={4,12,640,480};receipt.finalFrame={4,13,640,480};
    receipt.before={10,3};receipt.final={11,4};receipt.tick=120;
    check(receipt.valid());
    check(receipt.id()=="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    auto bad=receipt;bad.patchId[0]='X';check(!bad.valid());
    bad=receipt;bad.finalFrame.epoch++;check(!bad.valid());
    bad=receipt;bad.finalFrame.serial=12;check(!bad.valid());
    bad=receipt;bad.finalFrame.width++;check(!bad.valid());
    bad=receipt;bad.finalFrame.height++;check(!bad.valid());
    bad=receipt;bad.final.executedCommands=3;check(!bad.valid());
    bad=receipt;bad.final.executedCommands=5;check(!bad.valid());
    bad=receipt;bad.before.executedCommands=UINT64_MAX;bad.final.executedCommands=0;check(!bad.valid());
    bad=receipt;bad.kind=StudioMarkupObjectOutcome::Kind::RolledBack;check(!bad.valid());
    bad.final=bad.before;check(bad.valid());
    bad.final.checksum++;check(!bad.valid());
    bad=receipt;bad.kind=static_cast<StudioMarkupObjectOutcome::Kind>(255);check(!bad.valid());
    std::cout<<"MARKUP Object outcome: "<<count<<" checks passed\n";
}
