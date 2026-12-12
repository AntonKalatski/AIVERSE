// GPU-TWIN: exempt — control and I/O (operation log and merge of authored documents), no bulk numeric work.
#include "engine/collab/Document.h"
#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>

namespace aiverse::collab {

namespace {
std::string escapeSeg(const PathSeg& s) {
    std::string out;
    size_t from = 0;
    if (!s.byId && !s.key.empty() && s.key[0] == '#') { out = "~2"; from = 1; }
    for (char c : s.key.substr(from)) {
        if (c == '~') out += "~0";
        else if (c == '/') out += "~1";
        else out += c;
    }
    return s.byId ? "#" + out : out;
}

long indexOf(const Json& array, const std::string& id) {
    if (!array.isArray() || id.empty()) return -1;
    const auto& items = array.items();
    for (size_t i = 0; i < items.size(); ++i)
        if (elementId(items[i]) == id) return long(i);
    return -1;
}

// Position an element goes to when inserted after `after` ("" = first, missing anchor = last).
size_t insertPos(const Json& array, const std::string& after) {
    if (after.empty()) return 0;
    const long i = indexOf(array, after);
    return i < 0 ? array.items().size() : size_t(i + 1);
}

std::string previousId(const Json& array, size_t i) { return i == 0 ? std::string() : elementId(array.items()[i - 1]); }
} // namespace

Op Op::insert(Path array, Json element, std::string after) {
    Op o; o.kind = OpKind::Insert; o.path = std::move(array); o.id = elementId(element);
    o.value = std::move(element); o.after = std::move(after);
    return o;
}

std::string pathText(const Path& path) {
    std::string out;
    for (const auto& s : path) { out += '/'; out += escapeSeg(s); }
    return out;
}

bool parsePath(const std::string& text, Path& out) {
    out.clear();
    if (text.empty()) return true;
    if (text[0] != '/') return false;
    size_t i = 1;
    while (true) {
        if (out.size() >= kMaxPathDepth) return false;
        PathSeg seg;
        if (i < text.size() && text[i] == '#') { seg.byId = true; ++i; }
        std::string raw;
        while (i < text.size() && text[i] != '/') raw += text[i++];
        std::string key;
        for (size_t k = 0; k < raw.size(); ++k) {
            if (raw[k] != '~') { key += raw[k]; continue; }
            if (k + 1 >= raw.size()) return false;
            const char e = raw[++k];
            if (e == '0') key += '~';
            else if (e == '1') key += '/';
            else if (e == '2' && k == 1 && !seg.byId) key += '#';
            else return false;
        }
        if (seg.byId && key.empty()) return false;
        seg.key = std::move(key);
        out.push_back(std::move(seg));
        if (i >= text.size()) return true;
        ++i;   // '/'
    }
}

Path key(std::initializer_list<const char*> keys) {
    Path p;
    for (const char* k : keys) p.push_back({k, false});
    return p;
}

std::string elementId(const Json& item) {
    if (!item.isObject()) return {};
    const Json& id = item["id"];
    if (id.isString()) return id.str();
    if (id.isNumber()) return id.numberLiteral();
    return {};
}

bool keyedArray(const Json& array) {
    if (!array.isArray() || array.items().empty()) return false;
    std::set<std::string> seen;
    for (const auto& item : array.items()) {
        const std::string id = elementId(item);
        if (id.empty() || !seen.insert(id).second) return false;
    }
    return true;
}

const Json* find(const Json& doc, const Path& path) {
    const Json* at = &doc;
    for (const auto& s : path) {
        if (s.byId) {
            const long i = indexOf(*at, s.key);
            if (i < 0) return nullptr;
            at = &at->items()[size_t(i)];
        } else {
            if (!at->isObject() || !at->has(s.key)) return nullptr;
            at = &(*at)[s.key];
        }
    }
    return at;
}

Json* findMut(Json& doc, const Path& path) {
    Json* at = &doc;
    for (const auto& s : path) {
        if (s.byId) {
            const long i = indexOf(*at, s.key);
            if (i < 0) return nullptr;
            at = &at->at(size_t(i));
        } else {
            if (!at->isObject()) return nullptr;
            at = at->find(s.key);
            if (!at) return nullptr;
        }
    }
    return at;
}

bool apply(Json& doc, const Op& op) {
    switch (op.kind) {
    case OpKind::Set: {
        if (op.path.empty()) { if (equivalent(doc, op.value)) return false; doc = op.value; return true; }
        Json* at = &doc;
        for (size_t i = 0; i + 1 < op.path.size(); ++i) {
            const auto& s = op.path[i];
            if (s.byId) {
                const long k = indexOf(*at, s.key);
                if (k < 0) return false;
                at = &at->at(size_t(k));
            } else {
                if (!at->isObject()) return false;
                Json* next = at->find(s.key);
                at = next ? next : &at->member(s.key);   // creates an empty object
            }
        }
        const auto& last = op.path.back();
        if (last.byId) {
            const long k = indexOf(*at, last.key);
            if (k < 0 || !op.value.isObject() || elementId(op.value) != last.key) return false;
            Json& slot = at->at(size_t(k));
            if (equivalent(slot, op.value)) return false;
            slot = op.value;
            return true;
        }
        if (!at->isObject()) return false;
        if (Json* cur = at->find(last.key); cur && equivalent(*cur, op.value)) return false;
        at->set(last.key, op.value);
        return true;
    }
    case OpKind::Erase: {
        if (op.path.empty() || op.path.back().byId) return false;
        Path parent(op.path.begin(), op.path.end() - 1);
        Json* at = findMut(doc, parent);
        return at && at->isObject() && at->erase(op.path.back().key);
    }
    case OpKind::Insert: {
        Json* array = findMut(doc, op.path);
        if (!array || !array->isArray() || op.id.empty() || elementId(op.value) != op.id) return false;
        if (indexOf(*array, op.id) >= 0) return false;
        auto& items = array->itemsMut();
        items.insert(items.begin() + long(insertPos(*array, op.after)), op.value);
        return true;
    }
    case OpKind::Remove: {
        Json* array = findMut(doc, op.path);
        if (!array) return false;
        const long i = indexOf(*array, op.id);
        if (i < 0) return false;
        array->eraseAt(size_t(i));
        return true;
    }
    case OpKind::Move: {
        Json* array = findMut(doc, op.path);
        if (!array || op.id == op.after) return false;
        const long i = indexOf(*array, op.id);
        if (i < 0) return false;
        if (previousId(*array, size_t(i)) == op.after) return false;
        if (!op.after.empty() && indexOf(*array, op.after) < 0 && size_t(i) + 1 == array->items().size()) return false;
        auto& items = array->itemsMut();
        Json element = std::move(items[size_t(i)]);
        items.erase(items.begin() + i);
        items.insert(items.begin() + long(insertPos(*array, op.after)), std::move(element));
        return true;
    }
    }
    return false;
}

std::vector<Op> inverse(const Json& doc, const Op& op) {
    Json probe = doc;
    if (!apply(probe, op)) return {};
    switch (op.kind) {
    case OpKind::Set:
    case OpKind::Erase: {
        if (const Json* old = find(doc, op.path)) return {Op::set(op.path, *old)};
        // The Set created the member (and maybe empty parents): erase the topmost member it created.
        Path created = op.path;
        for (size_t n = 1; n <= op.path.size(); ++n) {
            Path prefix(op.path.begin(), op.path.begin() + long(n));
            if (!find(doc, prefix)) { created = prefix; break; }
        }
        return {Op::erase(created)};
    }
    case OpKind::Insert: return {Op::remove(op.path, op.id)};
    case OpKind::Remove: {
        const Json* array = find(doc, op.path);
        const long i = indexOf(*array, op.id);
        return {Op::insert(op.path, array->items()[size_t(i)], previousId(*array, size_t(i)))};
    }
    case OpKind::Move: {
        const Json* array = find(doc, op.path);
        const long i = indexOf(*array, op.id);
        return {Op::move(op.path, op.id, previousId(*array, size_t(i)))};
    }
    }
    return {};
}

bool effectHolds(const Json& doc, const Op& op) {
    switch (op.kind) {
    case OpKind::Set: { const Json* at = find(doc, op.path); return at && equivalent(*at, op.value); }
    case OpKind::Erase: return find(doc, op.path) == nullptr;
    case OpKind::Insert: { const Json* a = find(doc, op.path); return a && indexOf(*a, op.id) >= 0; }
    case OpKind::Remove: { const Json* a = find(doc, op.path); return !a || indexOf(*a, op.id) < 0; }
    case OpKind::Move: {
        const Json* a = find(doc, op.path);
        const long i = a ? indexOf(*a, op.id) : -1;
        return i >= 0 && (previousId(*a, size_t(i)) == op.after || indexOf(*a, op.after) < 0);
    }
    }
    return false;
}

bool equivalent(const Json& a, const Json& b) {
    if (a.type() != b.type()) return false;
    switch (a.type()) {
    case Json::Type::Null: return true;
    case Json::Type::Bool: return a.boolean() == b.boolean();
    case Json::Type::Number: return a.numberLiteral() == b.numberLiteral() || a.fx() == b.fx();
    case Json::Type::String: return a.str() == b.str();
    case Json::Type::Array: {
        if (a.items().size() != b.items().size()) return false;
        for (size_t i = 0; i < a.items().size(); ++i)
            if (!equivalent(a.items()[i], b.items()[i])) return false;
        return true;
    }
    case Json::Type::Object: {
        if (a.members().size() != b.members().size()) return false;
        for (const auto& [k, v] : a.members())
            if (!b.has(k) || !equivalent(v, b[k])) return false;
        return true;
    }
    }
    return false;
}

namespace {
void diffInto(const Json& a, const Json& b, Path& at, std::vector<Op>& out);

void diffKeyed(const Json& a, const Json& b, Path& at, std::vector<Op>& out) {
    std::unordered_map<std::string, const Json*> inB;
    for (const auto& item : b.items()) inB[elementId(item)] = &item;
    std::vector<std::string> order;   // a's ids after removals, kept in step with the emitted ops
    std::unordered_map<std::string, const Json*> inA;
    for (const auto& item : a.items()) {
        const std::string id = elementId(item);
        if (inB.count(id)) { order.push_back(id); inA[id] = &item; }
        else out.push_back(Op::remove(at, id));
    }
    std::string prev;
    for (size_t k = 0; k < b.items().size(); ++k) {
        const Json& item = b.items()[k];
        const std::string id = elementId(item);
        const size_t want = k;   // position in `order` once items before it are placed
        auto it = std::find(order.begin(), order.end(), id);
        if (it == order.end()) {
            out.push_back(Op::insert(at, item, prev));
            order.insert(order.begin() + long(want), id);
        } else {
            const size_t pos = size_t(it - order.begin());
            if (pos != want) {
                out.push_back(Op::move(at, id, prev));
                order.erase(it);
                order.insert(order.begin() + long(want), id);
            }
            at.push_back({id, true});
            diffInto(*inA[id], item, at, out);
            at.pop_back();
        }
        prev = id;
    }
}

void diffInto(const Json& a, const Json& b, Path& at, std::vector<Op>& out) {
    if (a.isObject() && b.isObject()) {
        for (const auto& [k, v] : a.members())
            if (!b.has(k)) { at.push_back({k, false}); out.push_back(Op::erase(at)); at.pop_back(); }
        for (const auto& [k, v] : b.members()) {
            at.push_back({k, false});
            if (!a.has(k)) out.push_back(Op::set(at, v));
            else diffInto(a[k], v, at, out);
            at.pop_back();
        }
        return;
    }
    if (a.isArray() && b.isArray() && !at.empty() && keyedArray(a) && keyedArray(b) && at.size() < kMaxPathDepth) {
        diffKeyed(a, b, at, out);
        return;
    }
    if (!equivalent(a, b)) out.push_back(Op::set(at, b));
}
} // namespace

std::vector<Op> diff(const Json& a, const Json& b, const Path& at) {
    std::vector<Op> out;
    Path p = at;
    diffInto(a, b, p, out);
    return out;
}

Json encodeOp(const Op& op) {
    static const char* kinds[] = {"set", "erase", "insert", "remove", "move"};
    Json j = Json::object();
    j.set("k", Json::string(kinds[int(op.kind)]));
    j.set("p", Json::string(pathText(op.path)));
    if (op.kind == OpKind::Remove || op.kind == OpKind::Move) j.set("id", Json::string(op.id));
    if (op.kind == OpKind::Insert || op.kind == OpKind::Move) j.set("after", Json::string(op.after));
    if (op.kind == OpKind::Set || op.kind == OpKind::Insert) j.set("v", op.value);
    return j;
}

bool decodeOp(const Json& j, Op& out, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return false; };
    if (!j.isObject()) return fail("op is not an object");
    const std::string k = j["k"].str();
    Op op;
    if (k == "set") op.kind = OpKind::Set;
    else if (k == "erase") op.kind = OpKind::Erase;
    else if (k == "insert") op.kind = OpKind::Insert;
    else if (k == "remove") op.kind = OpKind::Remove;
    else if (k == "move") op.kind = OpKind::Move;
    else return fail("unknown op kind");
    if (!j["p"].isString() || !parsePath(j["p"].str(), op.path)) return fail("bad op path");
    switch (op.kind) {
    case OpKind::Set:
        if (!j.has("v")) return fail("set without value");
        op.value = j["v"];
        break;
    case OpKind::Erase:
        if (op.path.empty() || op.path.back().byId) return fail("erase needs a member path");
        break;
    case OpKind::Insert:
        op.value = j["v"];
        op.id = elementId(op.value);
        if (op.id.empty()) return fail("insert needs an element with an id");
        if (!j["after"].isString()) return fail("insert needs an anchor");
        op.after = j["after"].str();
        break;
    case OpKind::Remove:
    case OpKind::Move:
        if (!j["id"].isString() || j["id"].str().empty()) return fail("op needs an element id");
        op.id = j["id"].str();
        if (op.kind == OpKind::Move) {
            if (!j["after"].isString()) return fail("move needs an anchor");
            op.after = j["after"].str();
        }
        break;
    }
    out = std::move(op);
    return true;
}

} // namespace aiverse::collab
