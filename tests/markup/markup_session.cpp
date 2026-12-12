#include "engine/markup/MarkupSession.h"
#include "engine/markup/MarkupImage.h"
#include "engine/markup/MarkupPixelPicking.h"
#include "engine/markup/MarkupOpaqueCapture.h"
#include "engine/render/CameraPng.h"
#include <cstdlib>
#include <limits>
#include <iostream>

using namespace aiverse::markup;
static void check(bool result) {
    if (!result) { std::cerr << "MARKUP invariant failed\n"; std::abort(); }
}
int main() {
    const FrameKey a{1, 42, 1920, 1080}, b{2, 42, 1920, 1080};
    const auto p = imagePoint({100, 50, 800, 450}, 500, 275);
    check(p && *p == Point{.5f, .5f});
    check(!imagePoint({100, 50, 800, 450}, 99, 275));
    check(!imagePoint({0, 0, 0, 450}, 0, 0));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    check(!validPoint({nan, .5f}));

    using A = PauseGate::Action;
    PauseGate gate;
    check(gate.enter(1, false, false) == A::Rejected); // remote session
    check(gate.enter(1, true, false) == A::Pause);
    check(gate.blocksGameplayInput() && !gate.canDraw(1, true));
    check(!gate.frameReady(a, true)); // no pause acknowledgement yet
    check(gate.pauseConfirmed(2, true) == A::Rejected);
    check(gate.pauseConfirmed(1, false) == A::Rejected);
    check(gate.pauseConfirmed(1, true) == A::Capture);
    check(!gate.frameReady(b, true) && !gate.frameReady(a, false));
    check(gate.frameReady(a, true) && gate.canDraw(1, true));
    check(!gate.canDraw(1, false) && !gate.canDraw(2, true));
    check(gate.leave(1, true) == A::Resume);
    check(!gate.resumeConfirmed(1, true));
    check(gate.resumeConfirmed(1, false) && !gate.blocksGameplayInput());
    check(gate.enter(1, true, true) == A::Capture); // preexisting pause
    check(gate.frameReady(a, true));
    check(gate.leave(1, true) == A::None);
    check(gate.enter(1, true, false) == A::Pause);
    check(gate.leave(1, false) == A::Rejected); // outstanding pause request
    check(gate.pauseRejected(1));
    check(gate.enter(1, true, false) == A::Pause);
    gate.runtimeReplaced();
    check(gate.leave(1, true) == A::Rejected && !gate.blocksGameplayInput());

    Session s;
    check(!s.beginFrame({}));
    check(s.beginFrame(a));
    check(!s.beginStroke(b, Tool::Pen, {0, 0}));
    check(!s.beginStroke(a, static_cast<Tool>(255), {0, 0}));
    check(!s.beginStroke(a, Tool::Pen, {nan, 0}));
    check(s.beginStroke(a, Tool::Ellipse, {.2f, .2f}));
    check(s.appendPoint(a, {.3f, .3f}));
    check(s.appendPoint(a, {.8f, .7f}));
    check(!s.snapshot(a));
    check(s.finishStroke(a));
    check(s.strokes().size() == 1 && s.strokes()[0].points.size() == 2);
    const auto box = bounds(s.strokes()[0]);
    check(box && box->right == .8f && box->bottom == .7f);
    check(s.setComment(a, "  "));
    check(!s.snapshot(a));
    check(s.setComment(a, "Fix shoreline"));
    check(!s.setComment(a, std::string(Session::MaxCommentBytes + 1, 'x')));
    auto packet = s.snapshot(a);
    check(packet && packet->comment == "Fix shoreline");
    const auto copied = agentClipboardText(*packet, {a, 123, std::string(40, 'a')});
    check(copied && copied->find("Fix shoreline") != std::string::npos);
    check(copied->find("Tick: 123") != std::string::npos);
    check(copied->find("Region 1 (ellipse)") != std::string::npos);
    check(!agentClipboardText(*packet, {b, 123, {}}));
    check(!agentClipboardText(*packet, {a, {}, "invalid"}));
    check(agentClipboardText(*packet, {a, {}, {}})->find("Tick: unknown") != std::string::npos);
    // Per-mark notes: one bounded printable line, exported under its region; a note alone
    // is enough instruction, and undo drops the note with its mark.
    check(!s.setNote(a, 1, "out of range") && !s.setNote(b, 0, "wrong frame"));
    check(!s.setNote(a, 0, "two\nlines") && !s.setNote(a, 0, std::string(MaxNoteBytes + 1, 'x')));
    check(s.setNote(a, 0, "Move the scout to [10,8]"));
    check(s.setComment(a, " "));
    auto noted = s.snapshot(a);
    check(noted && noted->strokes[0].note == "Move the scout to [10,8]");
    const auto notedText = agentClipboardText(*noted, {a, 1, {}});
    check(notedText && notedText->find("Region 1 (ellipse)") < notedText->find("  note: Move the scout to [10,8]\n"));
    check(notedText->find("(none; see region notes)") != std::string::npos);
    check(s.setNote(a, 0, "   ") && !s.snapshot(a));
    auto forged = *noted; forged.strokes[0].note = "bad\x01";
    check(!agentClipboardText(forged, {a, 1, {}}));
    check(s.setNote(a, 0, {}) && s.setComment(a, "Fix shoreline"));
    check(s.beginFrame(a) && s.strokes().size() == 1);
    check(s.undo(a) && !s.snapshot(a));
    check(packet->strokes.size() == 1);
    // Deleting one selected mark: the others keep their order and notes.
    for (float x : {.1f, .4f, .7f}) {
        check(s.beginStroke(a, Tool::Rectangle, {x, .1f}) && s.appendPoint(a, {x + .1f, .3f}) && s.finishStroke(a));
    }
    check(s.setNote(a, 0, "first") && s.setNote(a, 1, "second") && s.setNote(a, 2, "third"));
    check(!s.removeStroke(a, 3) && !s.removeStroke(b, 1));
    check(s.removeStroke(a, 1) && s.strokes().size() == 2 && s.strokes()[0].note == "first" &&
          s.strokes()[1].note == "third");
    check(s.beginStroke(a, Tool::Pen, {0, 0}) && !s.removeStroke(a, 0) && s.cancelStroke(a));
    check(s.removeStroke(a, 0) && s.removeStroke(a, 0) && s.strokes().empty());
    check(s.beginStroke(a, Tool::Pen, {0, 0}));
    check(!s.finishStroke(a));
    check(s.beginStroke(a, Tool::Arrow, {0, 0}));
    check(s.cancelStroke(a));
    check(s.beginStroke(a, Tool::Pen, {0, 0}));
    for (std::size_t i = 1; i < Session::MaxPoints; ++i)
        check(s.appendPoint(a, {float(i) / float(Session::MaxPoints), .5f}));
    check(!s.appendPoint(a, {1, 1}));
    check(s.finishStroke(a));
    for (std::size_t i = 1; i < Session::MaxStrokes; ++i) {
        check(s.beginStroke(a, Tool::Rectangle, {0, 0}));
        check(s.appendPoint(a, {1, 1}));
        check(s.finishStroke(a));
    }
    check(!s.beginStroke(a, Tool::Pen, {0, 0}));
    check(s.beginFrame(b));
    check(s.strokes().empty() && s.comment().empty() && !s.matches(a));
    check(!s.snapshot(a));
    s.invalidate();
    check(!s.matches(b));
    const FrameKey small{3, 5, 64, 32};
    const std::vector<std::uint8_t> pixels(64*32*4, 17);
    auto clean=attachmentImage(small,pixels,{},32);
    check(clean && clean->width==32 && clean->height==16);
    check(clean->rgba[0]==17 && clean->rgba[3]==255);
    const std::vector<Stroke> marks{{Tool::Pen,{{0,.5f},{1,.5f}}}};
    auto marked=attachmentImage(small,pixels,marks,64);
    check(marked && marked->rgba[(16*64+32)*4]==255);
    check(marked->rgba[0]==17 && pixels[0]==17 && pixels[(16*64+32)*4]==17);
    check(!attachmentImage(small,pixels,{{Tool::Arrow,{{0,0},{nan,1}}}}));
    check(!attachmentImage(small,std::span<const std::uint8_t>{},marks));
    for(auto tool:{Tool::Rectangle,Tool::Ellipse,Tool::Arrow})
        check(attachmentImage(small,pixels,{{tool,{{.2f,.2f},{.8f,.8f}}}}).has_value());
    std::vector<std::uint8_t> png;
    check(aiverse::render::cameraEncodePngRgba8(marked->width,marked->height,marked->rgba,png));
    check(png.size()>8 && png[0]==137 && png[1]==80 && png[2]==78 && png[3]==71);
    const auto mapped=agentClipboardText(*packet,{a,123,{},7});
    check(mapped && mapped->find("Map index: 7")!=std::string::npos);
    SceneContext scene;
    scene.serial=a.serial;
    scene.cameraEye={1,2,3};scene.cameraTarget={0,0,0};scene.fovY=.75f;
    scene.candidates={
        {(std::uint64_t(2)<<32)|42,{.5f,.5f},{1,0,2},7},
        {(std::uint64_t(3)<<32)|99,{.95f,.95f},{3,0,4},8}
    };
    check(validSceneContext(scene,a));
    const auto context=agentClipboardText(*packet,{a,123,{},7,&scene});
    check(context && context->find("index=42 generation=2")!=std::string::npos);
    check(context->find("index=99")==std::string::npos);
    check(context->find("Camera render-view eye=")!=std::string::npos);
    scene.serial=a.serial+1;
    const auto stale=agentClipboardText(*packet,{a,123,{},7,&scene});
    check(stale && stale->find("frame serial mismatch")!=std::string::npos);
    check(stale->find("index=42")==std::string::npos);
    scene.serial=a.serial;
    scene.candidates[0].screen.x=nan;
    check(!validSceneContext(scene,a));
    // Synthetic exact-size ID attachments; not a claim of GPU execution.
    const FrameKey pixelFrame{8,77,32,32};
    PixelOwnership ownership;
    ownership.frame=pixelFrame;
    ownership.coverage=PixelCoverage::OpaqueOnly;
    const PixelOwner p1{4,(std::uint64_t(2)<<32)|42},p2{4,(std::uint64_t(3)<<32)|42};
    ownership.owners={p1,p2,p1}; // multiple draw tokens, same ECS owner
    ownership.rgba.resize(32*32*4);
    ownership.depth.assign(32*32,.4f);
    const auto setPixel=[&](int x,int y,std::uint32_t token) {
        const auto bytes=encodePixelToken(token);
        std::copy(bytes.begin(),bytes.end(),ownership.rgba.begin()+(y*32+x)*4);
    };
    setPixel(4,4,1);setPixel(5,4,3);setPixel(7,7,2);
    setPixel(8,8,UINT32_MAX);setPixel(30,30,2);
    ownership.depth[4*32+4]=.2f;
    ownership.depth[4*32+5]=.7f;
    check(pixelToken(encodePixelToken(0x89abcdefu).data())==0x89abcdefu);
    std::uint64_t work=100000;
    const Stroke area{Tool::Rectangle,{{0,0},{.5f,.5f}}};
    const auto region=inspectPixelRegion(ownership,pixelFrame,area,work);
    check(region && region->pixels==256 && region->nonEcs==252 && region->unresolved==1);
    check(region->hits.size()==2 && region->hits[0].owner==p1 && region->hits[0].pixels==2);
    check(region->hits[0].depthPixels==2 && region->hits[0].minDepth==.2f && region->hits[0].maxDepth==.7f);
    check(region->hits[1].owner==p2 && region->hits[1].pixels==1);
    auto staleKey=pixelFrame;++staleKey.serial;
    check(!inspectPixelRegion(ownership,staleKey,area,work));
    auto staleEpoch=pixelFrame;++staleEpoch.epoch;
    check(!inspectPixelRegion(ownership,staleEpoch,area,work));
    const auto ellipse=inspectPixelRegion(ownership,pixelFrame,{Tool::Ellipse,{{0,0},{.5f,.5f}}},work);
    check(ellipse && ellipse->pixels<256 && ellipse->pixels>0);
    const auto polygon=inspectPixelRegion(ownership,pixelFrame,{Tool::Pen,{{0,0},{.5f,0},{0,.5f},{0,0}}},work);
    check(polygon && polygon->shape==RegionPixelReport::Shape::Polygon && polygon->pixels<256);
    const auto open=inspectPixelRegion(ownership,pixelFrame,{Tool::Pen,{{0,0},{.5f,.5f}}},work);
    check(open && open->shape==RegionPixelReport::Shape::OpenPenBounds);
    const auto arrow=inspectPixelRegion(ownership,pixelFrame,{Tool::Arrow,{{0,0},{.25f,.25f}}},work);
    check(arrow && arrow->shape==RegionPixelReport::Shape::ArrowTip && arrow->pixels>0);
    const auto report=pixelOwnershipReport({pixelFrame,{area},"test"},ownership);
    check(report && report->find("generation=2")!=std::string::npos && report->find("opaque only")!=std::string::npos);
    auto authored=ownership;
    authored.domain=PixelOwnerDomain::AuthoredScene;
    authored.owners={{pixelFrame.epoch,1},{pixelFrame.epoch,2},{pixelFrame.epoch,1}};
    check(!validPixelOwnership(authored,pixelFrame));
    check(validPixelOwnership(authored,pixelFrame,PixelOwnerDomain::AuthoredScene));
    check(!pixelOwnershipReport({pixelFrame,{area},"test"},authored));
    check(!inspectPixelRegion(authored,pixelFrame,area,work));
    const auto authoredRegion=inspectPixelRegion(authored,pixelFrame,area,work,PixelOwnerDomain::AuthoredScene);
    check(authoredRegion&&authoredRegion->hits.size()==2&&authoredRegion->hits[0].owner.entity==1);
    check(!inspectPixelRegion(ownership,pixelFrame,area,work,PixelOwnerDomain::AuthoredScene));
    authored.owners[0].entity=(std::uint64_t(2)<<32)|1;
    check(!validPixelOwnership(authored,pixelFrame,PixelOwnerDomain::AuthoredScene));
    authored.owners[0]={pixelFrame.epoch+1,1};
    check(!validPixelOwnership(authored,pixelFrame,PixelOwnerDomain::AuthoredScene));
    authored.owners[0]={pixelFrame.epoch,0};
    check(!validPixelOwnership(authored,pixelFrame,PixelOwnerDomain::AuthoredScene));
    std::uint64_t tiny=1;
    const auto rejected=inspectPixelRegion(ownership,pixelFrame,area,tiny);
    check(rejected && rejected->budgetExceeded && rejected->hits.empty());
    setPixel(9,9,99);
    const auto invalid=inspectPixelRegion(ownership,pixelFrame,area,work);
    check(invalid && invalid->invalidToken && invalid->hits.empty());
    ownership.depth.pop_back();
    check(!validPixelOwnership(ownership,pixelFrame));
    const FrameKey nativeFrame{9,81,4,1};
    const std::array<float,16> metadata{
        .4f,1.f,0.f,1.f,  // agrees with main depth and known token
        .3f,1.f,0.f,1.f,  // replay depth mismatch
        .4f,65535.f,65535.f,1.f, // unbound owner
        .4f,1.5f,0.f,1.f // malformed token
    };
    const std::array<float,4> nativeDepth{.4f,.4f,.4f,.4f};
    const auto bytes=[](const auto& values) {
        return std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(values.data()),sizeof(values));
    };
    auto decoded=decodeOpaqueMetadata(nativeFrame,{p1},bytes(metadata),bytes(nativeDepth));
    check(decoded && decoded->coverage==PixelCoverage::OpaqueOnly);
    check(pixelToken(decoded->rgba.data())==1);
    check(decoded->depth[0]==.4f);
    for(std::size_t i=1;i<4;++i) {
        check(pixelToken(decoded->rgba.data()+i*4)==UINT32_MAX);
        check(std::isnan(decoded->depth[i]));
    }
    check(!decodeOpaqueMetadata(nativeFrame,{p1},bytes(metadata).first(4),bytes(nativeDepth)));
    std::cout << "MARKUP session checks passed\n";
}
