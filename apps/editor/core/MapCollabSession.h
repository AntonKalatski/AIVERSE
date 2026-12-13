// Studio side of collaborative editing (docs/collab.md, stage C3): binds a MapDoc to a COLLAB session.
//
// One Studio hosts (HostServer on the LAN, its own participant over an in-process loopback); others join
// with the invite. sync() runs after every request and every frame: local map edits (any panel, the Scene
// brush, the agent link) are diffed against the last shared document and sent as one change; remote changes
// replace the map data without entering the MapDoc snapshot history. In a session undo/redo is per author
// (collab::Client), so Ctrl+Z never reverts someone else's edit.
//
// Not a compute algorithm (session plumbing); no GPU twin applies.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include "apps/editor/core/MapCollab.h"
#include "apps/editor/core/MapCollabFiles.h"
#include "apps/editor/core/MapCollabJournal.h"
#include "engine/collab/Link.h"
#include "engine/collab/Relay.h"

namespace aiverse::editor {

class MapCollabSession {
public:
    struct Identity { std::string name = "Studio", kind = "human", color; };
    MapCollabSession();
    ~MapCollabSession();

    // Starts hosting the open map. `address` is what others dial ("" = this machine's LAN address);
    // port 0 = the default (47390), or a free one when it is taken. Returns status() with the invite.
    Json host(MapDoc& map, const std::string& address, uint16_t port, bool loopbackOnly, const Identity& who);
    // Over the internet (C8): host through a room relay the developer runs (tools/collab, aiverse_collab_relay).
    // Set before host(); "" = LAN. Accepts "ws://host:port", "host:port" or "host" (default relay port).
    void setRelay(const std::string& relay) { relay_ = relay; }
    // Joins with an invite; the open map is replaced by the session's map at the first welcome.
    Json join(const std::string& invite, const Identity& who, collab::ParticipantLink::Connect connect = {});
    void leave();
    // C7 crash recovery. A hosted session journals every accepted change in the project; a clean leave deletes
    // the journal. recovery() describes one left by a session that did not end cleanly ({} when none):
    // {map, changes, startedMs, lastMs}. hostRecovered() restores the map (and shared files) from it and hosts.
    Json recovery() const;
    Json hostRecovered(MapDoc& map, const std::string& address, uint16_t port, bool loopbackOnly, const Identity& who);
    void discardRecovery() { CollabJournal::discard(projectDir_); }
    // Session history with authors, newest first: the host's journal (up to 1000), a participant's recent changes.
    Json history(size_t limit = 200) const;
    // Project whose content/ JSON documents are shared too (C4). Set before host() / join(); "" = map only.
    void setProjectDir(const std::string& dir) { projectDir_ = dir; }
    // Grows each time files from others were written (or removed) on disk: the host then reloads panels.
    uint64_t filesRevision() const { return files_.revision(); }
    bool active() const { return client_ != nullptr; }
    bool hosting() const { return server_ != nullptr; }

    // Pumps the network and reconciles the map. canWrite=false while a Scene stroke owns the MapDoc
    // (local and remote edits wait). Returns true when remote edits changed the map.
    // `author` 0 = the person at this Studio, 1 = the agent working through its agent link (own undo stack,
    // its name on the change).
    bool sync(MapDoc& map, bool canWrite, const std::string& label, uint64_t nowMs, int author = 0);
    // Per-author undo / redo of the map; returns {label, applied, skipped}. Throws when there is nothing.
    Json undo(MapDoc& map, uint64_t nowMs, int author = 0) { return step(map, false, nowMs, author); }
    Json redo(MapDoc& map, uint64_t nowMs, int author = 0) { return step(map, true, nowMs, author); }
    bool canUndo(int author = 0) const { return client_ && client_->canUndo(author); }
    bool canRedo(int author = 0) const { return client_ && client_->canRedo(author); }

    void setPresence(const Json& state);
    // Changes only the keys in `patch` (a null value removes the key); other keys stay. Returns false when
    // nothing changed, so callers can publish selection / camera every frame without flooding the link.
    bool mergePresence(const Json& patch);
    const Json& presence() const { return presence_; }
    // The local agent's name and status shown to everyone (presence "agent"); "" name clears it.
    void setAgentPresence(const std::string& name, const std::string& status);
    Json status() const;
    const collab::Client* client() const { return client_.get(); }

private:
    Json step(MapDoc& map, bool redo, uint64_t nowMs, int author);
    Json presence_ = Json::object();
    void pump(uint64_t nowMs);
    void applyRemote(MapDoc& map);
    bool reconcile(MapDoc& map, bool firstWelcome);   // remote document -> map + files; true when the map changed
    static Json withPart(const Json& doc, const char* key, const Json& value);
    std::string projectDir_;
    CollabProjectFiles files_;
    CollabJournal journal_;
    std::string journalMapPath(const MapDoc& map) const;
    std::string filesError_;
    size_t filesBackedUp_ = 0;

    std::unique_ptr<collab::HostServer> server_;
    std::unique_ptr<collab::RelayHost> relayHost_;
    std::string relay_, relayUrl_;
    std::unique_ptr<collab::Client> client_;
    std::unique_ptr<collab::ParticipantLink> link_;
    collab::Invite invite_;
    MapCollabCodec codec_;
    Json shared_;            // the document the MapDoc reflects
    bool hasShared_ = false;
    uint64_t seenRevision_ = 0;
    std::string error_;
};

// First non-loopback IPv4 address of this machine ("127.0.0.1" when there is none).
std::string primaryLanAddress();

} // namespace aiverse::editor
