// COLLAB document operations (docs/collab.md): a JSON tree edited by small, id-addressed operations.
//
// Arrays whose items are objects with an "id" member are addressed by that id ("#<id>" path segment),
// never by position, so concurrent inserts and removes never shift another participant's target.
// Every other array is one value (set as a whole). Application is deterministic: replicas that apply
// the same operations in the same order (the host's order) hold the same document.
//
// GPU-TWIN: exempt — control and I/O (operation log and merge of authored documents), no bulk numeric work.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "engine/data/Json.h"

namespace aiverse::collab {

constexpr size_t kMaxPathDepth = 32;

// One step of a path: an object member (key) or the element of an id-keyed array (byId).
struct PathSeg {
    std::string key;
    bool byId = false;
    bool operator==(const PathSeg& o) const { return byId == o.byId && key == o.key; }
};
using Path = std::vector<PathSeg>;

// Text form: "" is the root, "/entities/#e12/x". Inside a segment "~" is "~0", "/" is "~1", and a key
// that starts with "#" is written "~2..." so it is not read as an id.
std::string pathText(const Path& path);
bool parsePath(const std::string& text, Path& out);   // false on malformed text or depth > kMaxPathDepth
Path key(std::initializer_list<const char*> keys);    // convenience: plain member path

enum class OpKind : uint8_t { Set, Erase, Insert, Remove, Move };

struct Op {
    OpKind kind = OpKind::Set;
    Path path;            // Set / Erase: the target; Insert / Remove / Move: the id-keyed array
    std::string id;       // Insert / Remove / Move: the element
    std::string after;    // Insert / Move: the element it goes after ("" = first)
    Json value;           // Set: the new value; Insert: the element (an object whose "id" is `id`)

    static Op set(Path p, Json v) { Op o; o.kind = OpKind::Set; o.path = std::move(p); o.value = std::move(v); return o; }
    static Op erase(Path p) { Op o; o.kind = OpKind::Erase; o.path = std::move(p); return o; }
    static Op insert(Path array, Json element, std::string after = {});
    static Op remove(Path array, std::string id) { Op o; o.kind = OpKind::Remove; o.path = std::move(array); o.id = std::move(id); return o; }
    static Op move(Path array, std::string id, std::string after) {
        Op o; o.kind = OpKind::Move; o.path = std::move(array); o.id = std::move(id); o.after = std::move(after); return o;
    }
};

// The id of an array item: its "id" member (a string, or a number's literal); "" when it has none.
std::string elementId(const Json& item);
// True when every item is an object with a distinct, non-empty id (the array is addressed by id).
bool keyedArray(const Json& array);

const Json* find(const Json& doc, const Path& path);   // nullptr when any step is missing
Json* findMut(Json& doc, const Path& path);

// Applies one operation; false when it changed nothing (its target is gone, the id already exists, ...).
// A Set creates missing intermediate objects along member steps, never along id steps: a removed
// element ignores later writes into it.
bool apply(Json& doc, const Op& op);
// Operations that undo `op`, computed on `doc` as it is BEFORE `op` is applied; empty when `op` is a no-op.
std::vector<Op> inverse(const Json& doc, const Op& op);
// True while the effect of an applied `op` still stands in `doc` (nobody overwrote or removed it since).
bool effectHolds(const Json& doc, const Op& op);

// Operations that turn `a` into `b`: objects member by member, id-keyed arrays element by element
// (insert / remove / move / nested edits), any other changed value as one Set.
std::vector<Op> diff(const Json& a, const Json& b, const Path& at = {});
// Structural equality where object member order does not matter.
bool equivalent(const Json& a, const Json& b);

Json encodeOp(const Op& op);
bool decodeOp(const Json& json, Op& out, std::string* error = nullptr);   // hostile input: validates everything

} // namespace aiverse::collab
