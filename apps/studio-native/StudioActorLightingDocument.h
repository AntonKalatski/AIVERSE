#include "apps/editor/core/DocumentLightIdentity.h"
// Actor-project lighting adapter: modify a COPY and commit it via actor_set.
// Do not use MapDoc.extra for actor-project lighting: MapDoc::toJson() serializes fps instead.
#pragma once
#include "apps/editor/core/LightOps.h"
#include "StudioActorLightingContract.h"
#include "engine/render/SunShadowCascadeSettings.h"
#include <stdexcept>
#include <string>

namespace aiverse::studio {
inline Json actorLightingView(const Json& document) {
    Json result = Json::object();
    result.set("ok", Json::fromBool(true));
    result.set("lights", document["lights"].isArray() ? document["lights"] : Json::array());
    result.set("lighting", document["lighting"]);
    return result;
}
inline int64_t actorLightingIndex(const Json& params, const Json& items) {
    const Json& raw = params["index"];
    if (!raw.isNumber() || raw.toDouble() != double(raw.integer()))
        throw std::runtime_error("Light index must be an integer");
    const int64_t index=raw.integer(-1);
    if (index < 0 || !items.isArray() || uint64_t(index) >= items.size())
        throw std::runtime_error("Unknown light index");
    return index;
}
inline bool validStudioLightProperty(const std::string& key,const Json& value) {
    if (key=="color") {
        if (!value.isArray() || value.size()!=3) return false;
        for (const auto& channel:value.items())
            if (!channel.isNumber() || !std::isfinite(channel.toDouble()) ||
                channel.toDouble()<0 || channel.toDouble()>1) return false;
        return true;
    }
    return validActorLightingChange("studio.lightUpdate",key,value.toDouble(),value.isNumber(),
                                  value.isString(),value.str(),value.type()==Json::Type::Bool);
}
inline Json studioMapLightingPatch(const Json& params) {
    const auto key=params.getStr("key");
    const auto& value=params["value"];
    if (key=="weather") {
        if (!value.isObject() || value.size()!=3) throw std::runtime_error("Invalid weather settings");
        Json patch=Json::object();
        for (const char* field:{"time","clouds","storm"}) {
            if (!value[field].isNumber() || !validLightingScalar(field,value[field].toDouble()))
                throw std::runtime_error("Invalid weather setting");
            patch.set(field,value[field]);
        }
        patch.set("dayLength",Json::number(int64_t(0)));
        return patch;
    }
    const bool preset=key=="preset" && value.isString() &&
        (value.str().empty() || value.str()=="desert" || value.str()=="snow" ||
         value.str()=="volcanic" || value.str()=="overcast" || value.str()=="cave");
    const bool vsm=key=="sunVsmMode" && value.isString() && render::validSunVsmMode(value.str());
    const bool remove=key=="remove" && value.type()==Json::Type::Bool && value.boolean();
    if (!preset && !vsm && !remove && !(value.isNumber() && validLightingScalar(key,value.toDouble())))
        throw std::runtime_error("Invalid lighting parameter");
    Json patch=Json::object();
    patch.set(key,value);
    return patch;
}
inline Json studioLightPosition(const Json& params,double defaultX,double defaultZ) {
    Json result=Json::object();
    for (const char* key:{"x","z"}) {
        const auto& coordinate=params[key];
        const double fallback=std::string_view(key)=="x"?defaultX:defaultZ;
        const double value=params.has(key)?coordinate.toDouble():fallback;
        if ((params.has(key) && !coordinate.isNumber()) || !validLightScalar(key,value))
            throw std::runtime_error("Map coordinates out of range");
        result.set(key,Json::number(value,3));
    }
    return result;
}
inline Json editActorLighting(Json document, const std::string& method, const Json& params) {
    if (!document.isObject()) throw std::runtime_error("actor project document unavailable");
    if (method=="studio.lightingSet") {
        editor::patchMapLighting(document,studioMapLightingPatch(params));
    } else if (method=="studio.lightAdd") {
        Json item=studioLightPosition(params,0,0);
        item.set("height",Json::number(int64_t(1)));
        item.set("radius",Json::number(int64_t(4)));
        item.set("intensity",Json::number(1.5,3));
        if (!document["lights"].isArray()) document.set("lights",Json::array());
        document.member("lights").push(std::move(item));
    } else if (method=="studio.lightUpdate" || method=="studio.lightDelete") {
        const int64_t index=actorLightingIndex(params,document["lights"]);
        if (method=="studio.lightDelete") document.member("lights").eraseAt(size_t(index));
        else {
            const std::string key=params.getStr("key");
            const Json& value=params["value"];
            if (!validStudioLightProperty(key,value))
                throw std::runtime_error("Invalid light property");
            Json patch=Json::object();
            patch.set(key,value);
            editor::applyLightParams(document.member("lights").at(size_t(index)),patch);
        }
    } else throw std::runtime_error("Unsupported lighting method");
    editor::ensureDocumentLightIds(document);
    return document;
}
} // namespace aiverse::studio
