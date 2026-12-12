// COLLAB session (docs/collab.md): one host orders every change; participants keep a replica.
//
// Transport-agnostic: the host and the participants exchange newline-free JSON lines; the caller moves
// them over any reliable, ordered link (TCP line server, WebSocket, in-process loopback). Every line
// from the other side is treated as hostile: unknown or malformed messages are rejected, and the host
// never trusts an actor id written by a participant (identity is the connection).
//
// Merge model: the host applies changes in arrival order and assigns each a sequence number; the later
// write to a path wins; a removed element ignores later writes into it. A participant shows its own
// pending changes on top of the confirmed state and re-applies them after every remote change (rebase),
// so all replicas converge to the host's document. Undo is per participant and skips paths someone
// else changed after the edit.
//
// GPU-TWIN: exempt — control and I/O (operation log and merge of authored documents), no bulk numeric work.
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "engine/collab/Document.h"

namespace aiverse::collab {

constexpr int kProtocol = 1;
using ActorId = uint32_t;

struct Limits {
    size_t maxOpsPerChange = 4096;
    size_t maxLabelBytes = 256;
    size_t maxPresenceBytes = 4096;
    size_t maxSelection = 256;
    size_t maxParticipants = 32;
    size_t maxNameBytes = 64;
};

// One atomic group of operations by one participant (one undo step).
struct Change {
    ActorId actor = 0;        // set by the host from the connection
    uint64_t clientSeq = 0;   // participant's own counter, 1, 2, ...
    uint64_t base = 0;        // last host sequence the participant had seen (diagnostics)
    std::string label;
    std::vector<Op> ops;
};
Json encodeChange(const Change& c);
bool decodeChange(const Json& j, Change& out, const Limits& limits, std::string* error = nullptr);

// Who is in the session and what they look at. `state` holds only these keys (others are dropped):
// cursor {x,y,z} (world), pointer {panel,x,y} (2D), selection [ids], camera {pos:[3],target:[3],fov},
// panel, field (focused inspector path), status (agent's current task), lease [ids or region].
struct Presence {
    ActorId actor = 0;
    std::string name, color, kind = "human";   // kind: "human" or "agent"
    Json state = Json::object();
    bool online = false;
};
Json encodePresence(const Presence& p);
Json sanitizePresenceState(const Json& state, const Limits& limits);   // keeps known keys within the limits

// Colour for a participant without one: stable, distinct for the first 12 actors.
std::string defaultColor(ActorId actor);

// ---------------------------------------------------------------- host
class Host {
public:
    struct Out { int conn; std::string line; bool close = false; };
    explicit Host(Json document, Limits limits = {});

    // `conn` is the transport's id for one connection; the first line must be "hello".
    std::vector<Out> onLine(int conn, const std::string& line);
    std::vector<Out> onDisconnect(int conn);

    const Json& document() const { return doc_; }
    uint64_t seq() const { return seq_; }
    size_t online() const { return conns_.size(); }
    const std::map<ActorId, Presence>& participants() const { return people_; }
    // Each accepted change in order (journal, History with authors); called after it is applied.
    std::function<void(uint64_t seq, const Change&)> onAccepted;
    // Resume tokens; the default is std::random_device (the transport authenticates and encrypts the link).
    std::function<std::string()> tokenSource;

private:
    struct Actor { std::string token; uint64_t lastClientSeq = 0; };
    std::vector<Out> hello(int conn, const Json& msg);
    std::vector<Out> change(int conn, ActorId actor, const Json& msg);
    std::vector<Out> presence(int conn, ActorId actor, const Json& msg);
    std::vector<Out> toOthers(int conn, const std::string& line) const;
    std::vector<Out> toAll(const std::string& line) const;
    std::string newToken();

    Json doc_;
    Limits limits_;
    uint64_t seq_ = 0;
    ActorId nextActor_ = 1;
    std::map<int, ActorId> conns_;
    std::map<ActorId, Actor> actors_;
    std::map<ActorId, Presence> people_;
};

// ---------------------------------------------------------------- participant
class Client {
public:
    explicit Client(std::string name, std::string kind = "human", std::string color = {}, Limits limits = {});

    // First line on every (re)connection: carries the resume token after the first welcome.
    std::string helloLine() const;
    // A line from the host; returns the lines to send back (pending changes after a welcome).
    std::vector<std::string> onLine(const std::string& line);
    // The link dropped: edits keep working offline and are sent after the next welcome.
    void disconnected() { joined_ = false; }

    bool joined() const { return joined_; }
    bool everJoined() const { return everJoined_; }
    ActorId actor() const { return actor_; }
    uint64_t seq() const { return seq_; }
    const std::string& lastError() const { return error_; }

    const Json& document() const { return visible_; }    // confirmed + own pending changes
    const Json& confirmed() const { return confirmed_; }
    size_t pending() const { return pending_.size(); }
    // True once after remote changes, a rebase or a welcome changed document() (the UI refreshes).
    bool takeChanged() { const bool c = changed_; changed_ = false; return c; }

    // A local edit: applied at once and recorded for undo. Returns the line to send, "" when offline
    // (it is sent after the next welcome) or when nothing changed. Requires a first welcome.
    std::string edit(std::vector<Op> ops, std::string label);
    // The same from a whole edited document (diff against document()).
    std::string commit(const Json& after, std::string label) { return edit(diff(visible_, after), std::move(label)); }

    struct UndoResult { std::string line; std::string label; size_t applied = 0, skipped = 0; bool done = false; };
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    UndoResult undo() { return step(undo_, redo_); }
    UndoResult redo() { return step(redo_, undo_); }
    const std::string& undoLabel() const;

    // Presence: returns the line to send ("" when unchanged or offline). Throttling is the caller's.
    std::string setPresence(const Json& state);
    const std::map<ActorId, Presence>& peers() const { return peers_; }

private:
    struct Step { Op forward; std::vector<Op> inverse; };
    struct Entry { std::string label; std::vector<Step> steps; };
    struct Pending { uint64_t clientSeq; Change change; };
    std::string send(const Change& c) const;
    std::string record(std::vector<Op> ops, std::string label, std::deque<Entry>* stack);
    UndoResult step(std::deque<Entry>& from, std::deque<Entry>& to);
    void rebase();

    std::string name_, kind_, color_;
    Limits limits_;
    bool joined_ = false, everJoined_ = false, changed_ = false;
    ActorId actor_ = 0;
    std::string token_, error_;
    uint64_t seq_ = 0, clientSeq_ = 0;
    Json confirmed_, visible_;
    std::deque<Pending> pending_;
    std::deque<Entry> undo_, redo_;
    static constexpr size_t kMaxUndo = 256;
    Json presence_ = Json::object();
    std::map<ActorId, Presence> peers_;
};

} // namespace aiverse::collab
