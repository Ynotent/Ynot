// Live collaboration between Ynot apps, anywhere.
//
// One person hosts the open song; others join and get a copy. From then on every change
// anyone makes (edits, mixing, recordings) reaches everyone within a moment, and two people
// changing things at once end up with the same song (ynot::Replica: operations with
// hybrid-logical-clock timestamps). Recordings travel as their content-addressed files.
//
// Connections:
//   * Direct: guests connect to the host's computer (same network, or anywhere over a
//     private network such as Tailscale). The host passes messages between guests.
//   * Relay: everyone connects to a Ynot relay server with a room code (tools/relay); the
//     relay passes messages along. Use when a direct connection isn't possible.
// Undo history is cleared when someone else's change arrives (undo would otherwise undo it).
#pragma once

#include <juce_events/juce_events.h>

#include <map>
#include <memory>
#include <optional>
#include <set>

#include "ynot/collab.hpp"

namespace ynotapp {

class Session;

class CollabSession : private juce::Timer {
public:
    static constexpr int kDefaultPort = 47811;
    static constexpr int kDiscoveryPort = 47812;
    enum class Role { None, Host, Guest };

    explicit CollabSession(Session& session);
    ~CollabSession() override;

    // Host the open song: direct connections on `port`, announced on the local network.
    juce::String host(const juce::String& myName, int port = kDefaultPort, bool announce = true);
    // Host through a relay: returns the room code others type in (or an error in `error`).
    juce::String hostViaRelay(const juce::String& myName, const juce::String& relay, int relayPort, juce::String& error);
    // Join: the song is copied into `songsFolder` and opened.
    juce::String join(const juce::String& myName, const juce::String& address, int port, const juce::File& songsFolder);
    juce::String joinViaRelay(const juce::String& myName, const juce::String& relay, int relayPort, const juce::String& room,
                              const juce::File& songsFolder);
    void leave();

    Role role() const { return role_; }
    bool active() const { return role_ != Role::None; }
    bool joined() const { return replica_ != nullptr; }  // guests: the song has arrived
    juce::StringArray participants() const;
    juce::String roomCode() const { return room_; }
    juce::String statusText() const;
    juce::String lastError() const { return lastError_; }
    std::function<void()> onStatusChanged;

    // Songs hosted on the local network right now (for "Join").
    struct Found {
        juce::String song, hostName, address;
        int port = 0;
    };
    std::vector<Found> discovered() const;
    void startDiscovery();

    // Tests: push local changes now instead of waiting for the timer.
    void flushNow() { flushLocal(); }
    int mediaReceived() const { return mediaReceived_; }

private:
    class Link;
    class Server;
    friend class Link;

    void timerCallback() override;
    void flushLocal();
    void connected(Link& l);
    void disconnected(Link& l);
    void received(Link& l, const juce::MemoryBlock& m);
    void send(char type, const juce::String& json, Link* only = nullptr, Link* except = nullptr);
    void sendBytes(const juce::MemoryBlock& block, Link* only = nullptr, Link* except = nullptr);
    void sendMedia(const juce::String& mediaId, Link* only, Link* except);
    void requestMissingMedia(Link* to);
    void applyRemote(const std::vector<ynot::Operation>& ops);
    void sendPresence();
    void finishJoin(const ynot::Json& doc, const juce::String& song);
    juce::String hello() const;
    bool relay() const { return relayLink_ != nullptr; }

    Session& session_;
    Role role_ = Role::None;
    juce::String myName_, room_, actor_;
    juce::File songsFolder_;
    std::unique_ptr<ynot::Replica> replica_;
    std::unique_ptr<Server> server_;
    std::vector<std::unique_ptr<Link>> links_;  // host: one per guest; guest: one to the host/relay
    Link* relayLink_ = nullptr;
    std::map<Link*, juce::String> names_;      // direct host: who's on each link
    std::map<juce::String, juce::String> relayNames_;  // relay: actor -> name
    std::unique_ptr<juce::NetworkServiceDiscovery::Advertiser> advertiser_;
    std::unique_ptr<juce::NetworkServiceDiscovery::AvailableServiceList> discovery_;
    std::vector<ynot::Operation> pendingRemote_;  // held while recording
    std::set<std::string> requested_;
    int mediaReceived_ = 0;
    juce::String lastError_;
};

}  // namespace ynotapp
