#include "apps/studio-native/StudioSceneMarkupCapture.h"
#include "engine/markup/MarkupPixelIdentity.h"
#include <cstdlib>
#include <iostream>
#include <limits>
using namespace aiverse::studio;
static unsigned count=0;
static void check(bool result) {
    if(!result){std::cerr<<"Scene MARKUP check "<<count+1<<" failed\n";std::abort();}
    ++count;
}
int main() {
    const StudioSceneDocument doc{"project","map","history",5,9};
    const SceneMarkupCamera cam{{1,2,3},{4,5,6},1.f,.1f,100.f,false};
    const std::vector<std::uint8_t> rgba(8*4*4,17);
    check(cam.valid());
    SceneMarkupReadback r(doc,8,4);
    check(!r.ready()&&!r.take(doc));
    auto other=doc;++other.revision;
    check(!r.begin(other,12,8,4,cam));
    check(!r.begin(doc,0,8,4,cam));
    check(!r.begin(doc,12,4,8,cam));
    auto bad=cam;bad.eye[0]=std::numeric_limits<float>::quiet_NaN();
    check(!r.begin(doc,12,8,4,bad));
    check(r.begin(doc,12,8,4,cam));
    check(!r.begin(doc,13,8,4,cam));
    r.finish(8,4,rgba);
    check(r.ready());
    auto f=r.take(doc);
    check(f&&f->document==doc&&f->image.key==aiverse::markup::FrameKey{5,12,8,4});
    check(f&&f->camera.eye==cam.eye&&f->image.rgba==rgba);
    check(!r.take(doc));
    SceneMarkupReadback stale(doc,8,4);
    check(stale.begin(doc,12,8,4,cam));stale.finish(8,4,rgba);
    check(!stale.take(other));
    SceneMarkupReadback failed(doc,8,4);
    check(failed.begin(doc,12,8,4,cam));failed.finish(8,4,{});
    check(failed.ready()&&!failed.take(doc));
    SceneMarkupReadback unsubmitted(doc,8,4);unsubmitted.finish(8,4,rgba);
    check(unsubmitted.ready()&&!unsubmitted.take(doc));
    SceneMarkupReadback oversized(doc,4096,4096);
    check(!oversized.begin(doc,12,4096,4096,cam));
    const auto exists=[](const std::string& uid){return uid!="missing";};
    auto selection=SceneMarkupSelection::collect({"entity:@a","entity:@a","entity:@missing",
        "entity:3","entity:@","entity:@bad/path","entity:@line\nbreak","entity:@b-2"},exists);
    check(selection.ids==std::vector<std::string>{"entity:@a","entity:@b-2"});
    check(selection.omitted==6);
    check(SceneMarkupSelection::collect({"entity:@"+std::string(129,'x')},exists).ids.empty());
    std::vector<std::string> many;
    for(int i=0;i<100;++i)many.push_back("entity:@id-"+std::to_string(i));
    auto capped=SceneMarkupSelection::collect(many,exists);
    check(capped.ids.size()==32&&capped.omitted==68&&capped.ids.back()=="entity:@id-31");
    many.assign(128,"invalid");many.push_back("entity:@not-scanned");
    check(SceneMarkupSelection::collect(many,exists).ids.empty());
    check(SceneMarkupSelection::collect({},exists).omitted==0);
    SceneMarkupOwnerRoster roster;
    check(roster.empty()&&!roster.resolve(0));
    check(roster.token("entity:@a",exists)==1);
    check(roster.token("entity:@a",exists)==1);
    check(!roster.token("entity:@missing",exists)&&!roster.token("entity:@bad/path",exists));
    check(roster.token("entity:@b-2",exists)==2);
    check(roster.resolve(2)&&*roster.resolve(2)=="entity:@b-2"&&!roster.resolve(3));
    SceneMarkupReadback withOwners(doc,8,4);
    check(withOwners.begin(doc,21,8,4,cam,std::move(roster)));
    withOwners.finish(8,4,rgba);
    auto owned=withOwners.take(doc);
    check(owned&&owned->owners.resolve(1)&&*owned->owners.resolve(1)=="entity:@a"&&owned->image.key.serial==21);
    SceneMarkupOwnerRoster cappedRoster;
    for(std::size_t i=0;i<SceneMarkupOwnerRoster::MaxIds;++i)
        if(!cappedRoster.token("entity:@id-"+std::to_string(i),exists))std::abort();
    check(!cappedRoster.token("entity:@overflow",exists)&&cappedRoster.resolve(SceneMarkupOwnerRoster::MaxIds));
    using namespace aiverse::markup;
    PixelOwnership pixels;
    pixels.frame={doc.epoch,21,8,4};
    pixels.coverage=PixelCoverage::OpaqueOnly;
    pixels.owners={{doc.epoch,1},{doc.epoch,2}};
    pixels.rgba=rgba;
    pixels.domain=PixelOwnerDomain::AuthoredScene;
    check(validPixelOwnership(pixels,pixels.frame,PixelOwnerDomain::AuthoredScene));
    check(!validPixelOwnership(pixels,pixels.frame));
    check(!validPixelOwnership(pixels,{doc.epoch,22,8,4},PixelOwnerDomain::AuthoredScene));
    pixels.owners[0].world=doc.epoch+1;
    check(!validPixelOwnership(pixels,pixels.frame,PixelOwnerDomain::AuthoredScene));
    pixels.owners[0]={doc.epoch,(std::uint64_t(2)<<32)|1};
    check(!validPixelOwnership(pixels,pixels.frame,PixelOwnerDomain::AuthoredScene));
    pixels.owners[0]={doc.epoch,0};
    check(!validPixelOwnership(pixels,pixels.frame,PixelOwnerDomain::AuthoredScene));
    pixels.owners[0]={doc.epoch,1};
    check(!validPixelOwnership(pixels,pixels.frame,static_cast<PixelOwnerDomain>(100)));
    pixels.domain=PixelOwnerDomain::RuntimeEcs;
    check(validPixelOwnership(pixels,pixels.frame));
    check(!validPixelOwnership(pixels,pixels.frame,PixelOwnerDomain::AuthoredScene));
    std::cout<<"Scene MARKUP capture: "<<count<<" checks passed\n";
}
