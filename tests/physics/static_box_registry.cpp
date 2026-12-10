#include "engine/physics/StaticBoxPersistence.h"
#include <iostream>
#include <stdexcept>

using namespace aiverse;
using namespace aiverse::physics;
void check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
int main(){
    World w;PersistentEcsRegistry registry;
    registerStaticBoxAssetRefs(registry,w);
    const auto e=w.create();
    const StaticBoxAssetRef ref{7,3,{1.25,-2.5,0}};
    w.add<StaticBoxAssetRef>(e,ref);
    registry.seal();
    PersistentEcsRegistry::LoadedHash::Chunk chunk;
    check(registry.captureSchema(w,kStaticBoxAssetSchema,chunk),"capture component");
    check(chunk.version==1&&chunk.bytes.size()==52,"schema count + entity + reference only");
    w.get<StaticBoxAssetRef>(e).revision=99;
    check(registry.restoreSchemas(w,{chunk}),"restore component");
    check(w.get<StaticBoxAssetRef>(e)==ref,"restored exact asset identity");
    auto bad=chunk;bad.bytes.pop_back();
    w.get<StaticBoxAssetRef>(e).revision=77;
    check(!registry.restoreSchemas(w,{bad})&&w.get<StaticBoxAssetRef>(e).revision==77,"truncated transactional restore");
    w.destroy(e);const auto next=w.create();
    check(next.index==e.index&&next.gen!=e.gen,"generation changed");
    check(!registry.restoreSchemas(w,{chunk})&&!w.has<StaticBoxAssetRef>(next),"stale entity rejected");
    std::cout<<"PASS native registry asset reference round trip and stale generation\n";
}
