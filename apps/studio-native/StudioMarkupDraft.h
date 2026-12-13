#pragma once
// Browser input is untrusted. Reconstruct the shared MARKUP Session on the
// native owner and redact its exported text/image before any clipboard write.
#include "apps/studio-native/StudioMarkupCapture.h"
#include "engine/markup/MarkupRedact.h"
#include "engine/data/Json.h"
#include <stdexcept>

namespace aiverse::studio {
struct StudioMarkupDraft {
    markup::Annotation annotation;
    markup::Redactions redactions;
};
inline markup::Point studioMarkupPoint(const Json& p) {
    if(!p.isArray()||p.size()!=2||!p.items()[0].isNumber()||!p.items()[1].isNumber())
        throw std::runtime_error("Invalid MARKUP point");
    const double x=p.items()[0].toDouble(-1),y=p.items()[1].toDouble(-1);
    if(!(x>=0&&x<=1&&y>=0&&y<=1))throw std::runtime_error("MARKUP point outside the frame");
    return {float(x),float(y)};
}
inline StudioMarkupDraft studioMarkupDraft(const StudioMarkupFrame& frame,const Json& p) {
    using namespace markup;
    if(p.getStr("serial")!=std::to_string(frame.key.serial)||p.getStr("epoch")!=std::to_string(frame.key.epoch))
        throw std::runtime_error("MARKUP frame changed");
    const auto& strokes=p["strokes"];
    if(!strokes.isArray()||strokes.size()==0||strokes.size()>Session::MaxStrokes)
        throw std::runtime_error("MARKUP requires 1 to 128 strokes");
    Session session;
    if(!session.beginFrame(frame.key))throw std::runtime_error("Invalid MARKUP frame");
    for(const auto& stroke:strokes.items()) {
        const auto name=stroke.getStr("tool");
        Tool tool;
        if(name=="pen")tool=Tool::Pen;
        else if(name=="rectangle")tool=Tool::Rectangle;
        else if(name=="ellipse")tool=Tool::Ellipse;
        else if(name=="arrow")tool=Tool::Arrow;
        else throw std::runtime_error("Invalid MARKUP tool");
        const auto& points=stroke["points"];
        if(!points.isArray()||points.size()<2||points.size()>Session::MaxPoints||
           (tool!=Tool::Pen&&points.size()!=2))throw std::runtime_error("Invalid MARKUP stroke");
        if(!session.beginStroke(frame.key,tool,studioMarkupPoint(points.items().front())))
            throw std::runtime_error("MARKUP stroke refused");
        for(std::size_t i=1;i<points.size();++i)
            if(!session.appendPoint(frame.key,studioMarkupPoint(points.items()[i])))
                throw std::runtime_error("MARKUP point refused");
        if(!session.finishStroke(frame.key))throw std::runtime_error("Empty MARKUP stroke");
        // Optional per-mark note: the shared model validates length and bytes.
        if(stroke.has("note")) {
            if(!stroke["note"].isString()||!session.setNote(frame.key,session.strokes().size()-1,stroke.getStr("note")))
                throw std::runtime_error("Invalid MARKUP note");
        }
    }
    if(!p["comment"].isString()||!session.setComment(frame.key,p.getStr("comment")))
        throw std::runtime_error("Invalid MARKUP comment");
    auto annotation=session.snapshot(frame.key);
    if(!annotation)throw std::runtime_error("Write a comment or a mark note and finish the annotation");
    StudioMarkupDraft draft{std::move(*annotation),{}};
    const auto& rects=p["redactions"];
    if(!rects.isArray()||rects.size()>Redactions::MaxRects)
        throw std::runtime_error("Invalid redaction list");
    for(const auto& rect:rects.items()) {
        if(!rect.isArray()||rect.size()!=2||!draft.redactions.addRect({studioMarkupPoint(rect.items()[0]),studioMarkupPoint(rect.items()[1])}))
            throw std::runtime_error("Invalid redaction rectangle");
    }
    if(!p["terms"].isString()||p.getStr("terms").size()>4096||!draft.redactions.setTerms(p.getStr("terms")))
        throw std::runtime_error("Invalid redaction terms");
    return draft;
}
} // namespace aiverse::studio
