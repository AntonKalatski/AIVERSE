#include "apps/studio-native/StudioMarkupNativeIdentity.h"
#include <cstdlib>
#include <iostream>
using namespace aiverse::studio;
static unsigned count=0;
static void check(bool result) {
    if(!result){std::cerr<<"MARKUP native identity check "<<count+1<<" failed\n";std::abort();}
    ++count;
}
int main() {
    const std::string build(40,'a'), project(64,'b'), nonce(32,'c');
    const auto scope=markupNativeScope(build,project,project,nonce,1);
    check(scope&&scope->valid());
    check(scope&&scope->buildSha==build&&scope->projectHash==project&&scope->sessionId==nonce&&scope->runtimeEpoch==1);
    check(!markupNativeScope("",project,project,nonce,1));
    check(!markupNativeScope(std::string(40,'0'),project,project,nonce,1));
    check(!markupNativeScope(std::string(40,'A'),project,project,nonce,1));
    check(!markupNativeScope(build,std::string(64,'0'),std::string(64,'0'),nonce,1));
    check(!markupNativeScope(build,project,std::string(64,'d'),nonce,1));
    check(!markupNativeScope(build,project,project,"",1));
    check(!markupNativeScope(build,project,project,std::string(32,'0'),1));
    check(!markupNativeScope(build,project,project,nonce,0));
    const auto digest=aiverse::pack::sha256("{}",2);
    check(aiverse::pack::toHex(digest.data(),digest.size())=="44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a");
    const auto id=markupSessionNonce();
    if(id) {
        check(markupNonzeroHex(*id,32));
        const auto dir=std::filesystem::temp_directory_path()/("aiverse-markup-identity-"+*id);
        check(std::filesystem::create_directory(dir));
        check(!markupProjectHash(dir));
        {std::ofstream f(dir/"game.json",std::ios::binary);f<<"{}";}
        check(markupProjectHash(dir)==aiverse::pack::toHex(digest.data(),digest.size()));
        {std::ofstream f(dir/"game.json",std::ios::binary);f<<"{}\n";}
        check(markupProjectHash(dir)!=aiverse::pack::toHex(digest.data(),digest.size()));
        {std::ofstream f(dir/"game.json",std::ios::binary);}
        check(!markupProjectHash(dir));
        std::filesystem::remove_all(dir);
    }else std::cout<<"Native entropy unavailable: file fixture skipped\n";
    std::cout<<"MARKUP native identity: "<<count<<" checks passed\n";
}
