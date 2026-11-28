#include "CollabSession.h"

#include "Session.h"

namespace ynotapp {

namespace {
constexpr juce::uint32 kMagic = 0x594E4F54;  // "YNOT"

juce::String toJsonText(const ynot::Json& j) { return juce::String(j.dump()); }

ynot::Json parse(const juce::MemoryBlock& m, size_t offset = 1) {
    if (m.getSize() <= offset) return {};
    try {
        return ynot::Json::parse(std::string(static_cast<const char*>(m.getData()) + offset, m.getSize() - offset));
    } catch (...) {
        return {};
    }
}

// Media file names come from other people's computers: only "media/<safe name>" is accepted,
// so nothing can be written outside the song folder.
bool safeMediaName(const std::string& n) {
    if (n.rfind("media/", 0) != 0 || n.size() <= 6 || n.size() > 200) return false;
    for (size_t i = 6; i < n.size(); ++i) {
        const char c = n[i];
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-')) return false;
    }
    return n.find("..") == std::string::npos;
}

bool onlyMixChanges(const std::vector<ynot::Operation>& ops) {
    for (const auto& op : ops)
        if (op.kind != ynot::OpKind::Set ||
            !(op.key == "gainDb" || op.key == "pan" || op.key == "mute" || op.key == "solo" || op.key == "masterGainDb"))
            return false;
    return true;
}
}  // namespace

class CollabSession::Link : public juce::InterprocessConnection {
public:
    explicit Link(CollabSession& o) : juce::InterprocessConnection(true, kMagic), owner(o) {}
    ~Link() override { disconnect(); }
    void connectionMade() override { owner.connected(*this); }
    void connectionLost() override { owner.disconnected(*this); }
    void messageReceived(const juce::MemoryBlock& m) override { owner.received(*this, m); }
    CollabSession& owner;
};

class CollabSession::Server : public juce::InterprocessConnectionServer {
public:
    explicit Server(CollabSession& o) : owner(o) {}
    juce::InterprocessConnection* createConnectionObject() override {
        owner.links_.push_back(std::make_unique<Link>(owner));
        return owner.links_.back().get();
    }
    CollabSession& owner;
};

CollabSession::CollabSession(Session& session) : session_(session) { actor_ = juce::String(ynot::newId()).substring(0, 12); }

CollabSession::~CollabSession() {
    onStatusChanged = nullptr;  // the window may already be going away
    leave();
}

juce::String CollabSession::hello() const {
    ynot::Json h = ynot::Json::object();
    h["name"] = myName_.toStdString();
    h["actor"] = actor_.toStdString();
    return toJsonText(h);
}

juce::String CollabSession::host(const juce::String& myName, int port, bool announce) {
    if (!session_.hasProject()) return "Open a song first.";
    leave();
    myName_ = myName;
    server_ = std::make_unique<Server>(*this);
    if (!server_->beginWaitingForSocket(port)) {
        server_.reset();
        return "Couldn't open port " + juce::String(port) + " (is another Ynot already hosting?).";
    }
    role_ = Role::Host;
    replica_ = std::make_unique<ynot::Replica>(actor_.toStdString(), ynot::projectToJson(session_.project()));
    if (announce)
        advertiser_ = std::make_unique<juce::NetworkServiceDiscovery::Advertiser>(
            "ynot-collab", juce::String(session_.project().name) + "|" + myName, kDiscoveryPort, port);
    startTimer(100);
    if (onStatusChanged) onStatusChanged();
    return {};
}

juce::String CollabSession::hostViaRelay(const juce::String& myName, const juce::String& relayHost, int relayPort,
                                         juce::String& error) {
    error = {};
    if (!session_.hasProject()) {
        error = "Open a song first.";
        return {};
    }
    leave();
    myName_ = myName;
    links_.push_back(std::make_unique<Link>(*this));
    relayLink_ = links_.back().get();
    if (!relayLink_->connectToSocket(relayHost, relayPort, 5000)) {
        links_.clear();
        relayLink_ = nullptr;
        error = "Couldn't reach the relay at " + relayHost + ":" + juce::String(relayPort) + ".";
        return {};
    }
    role_ = Role::Host;
    replica_ = std::make_unique<ynot::Replica>(actor_.toStdString(), ynot::projectToJson(session_.project()));
    // A short code anyone can read out over the phone.
    const char* letters = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    juce::Random rnd;
    for (int i = 0; i < 6; ++i) room_ += letters[rnd.nextInt(32)];
    ynot::Json r = ynot::Json::object();
    r["room"] = room_.toStdString();
    r["create"] = true;
    r["name"] = myName.toStdString();
    r["actor"] = actor_.toStdString();
    send('R', toJsonText(r));
    startTimer(100);
    if (onStatusChanged) onStatusChanged();
    return room_;
}

juce::String CollabSession::join(const juce::String& myName, const juce::String& address, int port,
                                 const juce::File& songsFolder) {
    leave();
    myName_ = myName;
    songsFolder_ = songsFolder;
    links_.push_back(std::make_unique<Link>(*this));
    if (!links_.back()->connectToSocket(address.trim(), port, 5000)) {
        links_.clear();
        return "Couldn't connect to " + address + ":" + juce::String(port) +
               ". Check the address, and that the host has started collaborating.";
    }
    role_ = Role::Guest;
    send('H', hello());
    startTimer(100);
    if (onStatusChanged) onStatusChanged();
    return {};
}

juce::String CollabSession::joinViaRelay(const juce::String& myName, const juce::String& relayHost, int relayPort,
                                         const juce::String& room, const juce::File& songsFolder) {
    leave();
    myName_ = myName;
    songsFolder_ = songsFolder;
    room_ = room.trim().toUpperCase();
    links_.push_back(std::make_unique<Link>(*this));
    relayLink_ = links_.back().get();
    if (!relayLink_->connectToSocket(relayHost, relayPort, 5000)) {
        links_.clear();
        relayLink_ = nullptr;
        return "Couldn't reach the relay at " + relayHost + ":" + juce::String(relayPort) + ".";
    }
    role_ = Role::Guest;
    ynot::Json r = ynot::Json::object();
    r["room"] = room_.toStdString();
    r["name"] = myName.toStdString();
    r["actor"] = actor_.toStdString();
    send('R', toJsonText(r));
    send('H', hello());
    startTimer(100);
    if (onStatusChanged) onStatusChanged();
    return {};
}

void CollabSession::leave() {
    stopTimer();
    if (role_ != Role::None) flushLocal();
    advertiser_.reset();
    if (server_) server_->stop();
    server_.reset();
    relayLink_ = nullptr;
    links_.clear();
    names_.clear();
    relayNames_.clear();
    replica_.reset();
    pendingRemote_.clear();
    requested_.clear();
    room_ = {};
    const bool was = role_ != Role::None;
    role_ = Role::None;
    if (was && onStatusChanged) onStatusChanged();
}

juce::StringArray CollabSession::participants() const {
    juce::StringArray p;
    if (role_ == Role::None) return p;
    p.add(myName_ + " (you)");
    for (const auto& [l, n] : names_) p.add(n);
    for (const auto& [a, n] : relayNames_)
        if (a != actor_) p.add(n);
    return p;
}

juce::String CollabSession::statusText() const {
    if (role_ == Role::None) return {};
    if (role_ == Role::Guest && !joined()) return "Joining...";
    const auto p = participants();
    return "Live: " + p.joinIntoString(", ");
}

void CollabSession::startDiscovery() {
    if (!discovery_) {
        discovery_ = std::make_unique<juce::NetworkServiceDiscovery::AvailableServiceList>("ynot-collab", kDiscoveryPort);
        discovery_->onChange = [this] { if (onStatusChanged) onStatusChanged(); };
    }
}

std::vector<CollabSession::Found> CollabSession::discovered() const {
    std::vector<Found> out;
    if (!discovery_) return out;
    for (const auto& s : discovery_->getServices()) {
        Found f;
        f.song = s.description.upToFirstOccurrenceOf("|", false, false);
        f.hostName = s.description.fromFirstOccurrenceOf("|", false, false);
        f.address = s.address.toString();
        f.port = s.port;
        out.push_back(f);
    }
    return out;
}

void CollabSession::send(char type, const juce::String& json, Link* only, Link* except) {
    juce::MemoryBlock b;
    b.append(&type, 1);
    const auto utf8 = json.toStdString();
    b.append(utf8.data(), utf8.size());
    sendBytes(b, only, except);
}

void CollabSession::sendBytes(const juce::MemoryBlock& block, Link* only, Link* except) {
    for (auto& l : links_)
        if ((!only || l.get() == only) && l.get() != except && l->isConnected()) l->sendMessage(block);
}

void CollabSession::sendMedia(const juce::String& mediaId, Link* only, Link* except) {
    const auto* m = session_.project().findMedia(mediaId.toStdString());
    if (!m || !safeMediaName(m->fileName)) return;
    const auto file = session_.packageDir().getChildFile(m->fileName);
    juce::MemoryBlock data;
    if (!file.loadFileAsData(data)) return;
    ynot::Json h = ynot::Json::object();
    h["id"] = m->id;
    h["fileName"] = m->fileName;
    h["sha256"] = m->sha256;
    const auto header = h.dump();
    juce::MemoryBlock b;
    const char t = 'M';
    b.append(&t, 1);
    const auto len = static_cast<juce::uint32>(header.size());
    const juce::uint32 le = juce::ByteOrder::swapIfBigEndian(len);
    b.append(&le, 4);
    b.append(header.data(), header.size());
    b.append(data.getData(), data.getSize());
    sendBytes(b, only, except);
}

void CollabSession::requestMissingMedia(Link* to) {
    ynot::Json ids = ynot::Json::array();
    for (const auto& m : session_.project().media) {
        if (requested_.count(m.id) || !safeMediaName(m.fileName)) continue;
        if (session_.packageDir().getChildFile(m.fileName).existsAsFile()) continue;
        ids.push(m.id);
        requested_.insert(m.id);
    }
    if (ids.size() == 0) return;
    ynot::Json q = ynot::Json::object();
    q["ids"] = ids;
    send('Q', toJsonText(q), to);
}

void CollabSession::sendPresence() {
    if (role_ != Role::Host) return;
    ynot::Json p = ynot::Json::object();
    ynot::Json names = ynot::Json::array();
    names.push(myName_.toStdString());
    for (const auto& [l, n] : names_) names.push(n.toStdString());
    for (const auto& [a, n] : relayNames_) names.push(n.toStdString());
    p["names"] = names;
    send('P', toJsonText(p));
}

void CollabSession::connected(Link&) {
    if (onStatusChanged) onStatusChanged();
}

void CollabSession::disconnected(Link& l) {
    Link* gone = &l;
    names_.erase(gone);
    juce::MessageManager::callAsync([this, gone] {
        for (auto it = links_.begin(); it != links_.end(); ++it)
            if (it->get() == gone) {
                const bool wasRelay = gone == relayLink_;
                links_.erase(it);
                if (role_ == Role::Guest || wasRelay) {
                    // The host (or relay) went away: the song stays here, as a normal song.
                    relayLink_ = nullptr;
                    leave();
                    return;
                }
                break;
            }
        sendPresence();
        if (onStatusChanged) onStatusChanged();
    });
}

void CollabSession::received(Link& l, const juce::MemoryBlock& m) {
    if (m.getSize() == 0) return;
    const char type = static_cast<const char*>(m.getData())[0];
    const bool forward = role_ == Role::Host && !relay();  // the host passes things between guests
    switch (type) {
        case 'H': {  // someone arrived
            const auto j = parse(m);
            const juce::String name(j.getString("name", "Guest"));
            if (role_ != Role::Host || !replica_) break;
            if (relay()) relayNames_[juce::String(j.getString("actor", ""))] = name;
            else names_[&l] = name;
            flushLocal();
            ynot::Json s = ynot::Json::object();
            s["doc"] = replica_->document();
            s["song"] = session_.project().name;
            send('S', toJsonText(s), relay() ? nullptr : &l);
            sendPresence();
            if (onStatusChanged) onStatusChanged();
            break;
        }
        case 'S': {  // the song (guests, once)
            if (role_ != Role::Guest || replica_) break;
            const auto j = parse(m);
            if (const auto* doc = j.find("doc"); doc && doc->isObject()) finishJoin(*doc, juce::String(j.getString("song", "Shared song")));
            break;
        }
        case 'O': {  // changes
            const auto j = parse(m);
            if (!j.isArray() || !replica_) break;
            std::vector<ynot::Operation> ops;
            for (const auto& o : j.asArray()) {
                try {
                    ops.push_back(ynot::Operation::fromJson(o));
                } catch (...) {
                }
            }
            if (forward) sendBytes(m, nullptr, &l);
            applyRemote(ops);
            requestMissingMedia(relay() ? nullptr : (role_ == Role::Guest ? links_.front().get() : &l));
            break;
        }
        case 'Q': {  // someone needs recordings
            if (relay() && role_ != Role::Host) break;  // through a relay, the host answers
            const auto j = parse(m);
            if (const auto* ids = j.find("ids"); ids && ids->isArray())
                for (const auto& id : ids->asArray())
                    if (id.isString()) sendMedia(juce::String(id.asString()), relay() ? nullptr : &l, nullptr);
            break;
        }
        case 'M': {  // a recording
            if (m.getSize() < 5) break;
            const auto* p = static_cast<const char*>(m.getData());
            juce::uint32 len = 0;
            std::memcpy(&len, p + 1, 4);
            len = juce::ByteOrder::swapIfBigEndian(len);
            if (5 + static_cast<size_t>(len) > m.getSize()) break;
            ynot::Json h;
            try {
                h = ynot::Json::parse(std::string(p + 5, len));
            } catch (...) {
                break;
            }
            const std::string fileName = h.getString("fileName", "");
            if (!safeMediaName(fileName)) break;
            const auto* bytes = p + 5 + len;
            const size_t n = m.getSize() - 5 - len;
            const std::string sha = h.getString("sha256", "");
            if (!sha.empty() && ynot::sha256Hex(bytes, n) != sha) break;  // damaged in transit
            const auto file = session_.packageDir().getChildFile(fileName);
            if (!file.existsAsFile()) {
                file.getParentDirectory().createDirectory();
                file.replaceWithData(bytes, n);
                ++mediaReceived_;
                session_.reload();
            }
            if (forward) sendBytes(m, nullptr, &l);
            break;
        }
        case 'P': {  // who's here (from the host)
            if (role_ != Role::Guest) break;
            const auto j = parse(m);
            names_.clear();
            relayNames_.clear();
            if (const auto* names = j.find("names"); names && names->isArray()) {
                int i = 0;
                for (const auto& n : names->asArray())
                    if (n.isString() && juce::String(n.asString()) != myName_) relayNames_[juce::String(i++)] = juce::String(n.asString());
            }
            if (onStatusChanged) onStatusChanged();
            break;
        }
        case 'E': {  // the relay refused (e.g. wrong code)
            lastError_ = juce::String(parse(m).getString("error", "The relay refused the connection."));
            juce::MessageManager::callAsync([this] { leave(); });
            break;
        }
        case 'X': {  // the relay says someone left
            const auto j = parse(m);
            relayNames_.erase(juce::String(j.getString("actor", "")));
            sendPresence();
            if (onStatusChanged) onStatusChanged();
            break;
        }
        default: break;
    }
}

void CollabSession::finishJoin(const ynot::Json& doc, const juce::String& song) {
    songsFolder_.createDirectory();
    const auto dir = songsFolder_.getNonexistentChildFile(song + " (shared)", ".ynot");
    ynot::Project p;
    try {
        p = ynot::projectFromJson(doc);
    } catch (...) {
        leave();
        return;
    }
    session_.openShared(dir, p);
    replica_ = std::make_unique<ynot::Replica>(actor_.toStdString(), doc);
    requestMissingMedia(relay() ? nullptr : links_.front().get());
    if (onStatusChanged) onStatusChanged();
}

void CollabSession::applyRemote(const std::vector<ynot::Operation>& ops) {
    if (ops.empty() || !replica_) return;
    if (session_.isRecording()) {  // hold them until the take is finished
        pendingRemote_.insert(pendingRemote_.end(), ops.begin(), ops.end());
        return;
    }
    flushLocal();  // our own unsent changes go first, so nothing is lost
    for (const auto& op : ops) replica_->receive(op);
    try {
        session_.applyRemoteProject(replica_->project(), onlyMixChanges(ops));
    } catch (...) {
    }
}

void CollabSession::flushLocal() {
    if (!replica_ || session_.isRecording()) return;
    const auto ops = replica_->commitDocument(ynot::projectToJson(session_.project()));
    if (ops.empty()) return;
    ynot::Json arr = ynot::Json::array();
    for (const auto& op : ops) arr.push(op.toJson());
    send('O', toJsonText(arr));
    // New recordings go out with the change that added them.
    for (const auto& op : ops)
        if (op.kind == ynot::OpKind::Insert && op.key == "media" && op.path.empty())
            sendMedia(juce::String(op.value.getString("id", "")), nullptr, nullptr);
}

void CollabSession::timerCallback() {
    if (!pendingRemote_.empty() && !session_.isRecording()) {
        auto ops = std::move(pendingRemote_);
        pendingRemote_.clear();
        applyRemote(ops);
    }
    flushLocal();
}

}  // namespace ynotapp
