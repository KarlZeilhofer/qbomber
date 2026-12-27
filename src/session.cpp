#include "session.hpp"
#include "prediction.hpp"
#ifdef __EMSCRIPTEN__
#include "browser.hpp"
#endif
#include "socket.hpp"
#include "wire.hpp"

#include <array>
#include <chrono>
#include <charconv>
#include <deque>
#include <limits>
#include <optional>

namespace qb {
namespace {
using namespace wire;
constexpr size_t maxFrame = 16000;
constexpr size_t chunkSize = 1000;
constexpr uint32_t firstBot = 0x80000000u;

struct Frame {
    Bytes bytes;
    bool disposable{};
};
struct Link {
    net::Socket socket;
    sockaddr_in peer{}, datagram{};
    uint32_t id{}, token{};
    double lastSeen{}, udpSeen{-10.0};
    InputQueue inputs;
    uint16_t pingMs{UINT16_MAX};
    Bytes buffer;
    std::deque<Frame> pending;
    size_t sent{};
    bool connecting{}, closing{}, failed{};

    void queue(Writer message, bool disposable = false) {
        if (disposable) {
            for (auto iter = pending.begin(); iter != pending.end();) {
                if (iter->disposable && (iter != pending.begin() || sent == 0)) iter = pending.erase(iter);
                else ++iter;
            }
        }
        if (pending.size() >= 128) { failed = true; return; }
        Writer size;
        size.u16(static_cast<unsigned>(message.data.size()));
        size.data.insert(size.data.end(), message.data.begin(), message.data.end());
        pending.push_back({std::move(size.data), disposable});
    }

    bool connectReady() {
        if (!connecting) return true;
        fd_set writable;
        FD_ZERO(&writable);
        FD_SET(socket.get(), &writable);
        timeval timeout{};
        if (select(static_cast<int>(socket.get() + 1), nullptr, &writable, nullptr, &timeout) <= 0) return false;
        int error = 0;
        net::Length size = sizeof(error);
        failed = getsockopt(socket.get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) != 0 || error != 0;
        connecting = false;
        return !failed;
    }

    void flush() {
        if (failed || !connectReady()) return;
        while (!pending.empty()) {
            const auto& data = pending.front().bytes;
#ifdef __EMSCRIPTEN__
            int amount = browserSend(data.data()+sent,data.size()-sent);
            if (!amount) break;
#else
            int amount = ::send(socket.get(), reinterpret_cast<const char*>(data.data() + sent),
                                static_cast<int>(data.size() - sent), net::sendFlags);
            if (amount < 0 && net::blocked()) break;
#endif
            if (amount <= 0) { failed = true; return; }
            sent += amount;
            if (sent == data.size()) { pending.pop_front(); sent = 0; }
        }
        if (closing && pending.empty()) failed = true;
    }

    template<class Receive>
    void read(double now, Receive receive) {
        if (failed || closing || !connectReady()) return;
        std::array<uint8_t, 8192> bytes{};
        for (int attempt = 0; attempt < 8; ++attempt) {
#ifdef __EMSCRIPTEN__
            int amount = browserRead(bytes.data(),bytes.size());
            if (!amount) return;
#else
            int amount = recv(socket.get(), reinterpret_cast<char*>(bytes.data()), static_cast<int>(bytes.size()), 0);
            if (amount < 0 && net::blocked()) return;
#endif
            if (amount <= 0) { failed = true; return; }
            lastSeen = now;
            buffer.insert(buffer.end(), bytes.begin(), bytes.begin() + amount);
            size_t consumed = 0;
            while (buffer.size() - consumed >= 2) {
                size_t length = buffer[consumed] * 256u + buffer[consumed + 1];
                if (!length || length > maxFrame) { failed = true; return; }
                if (buffer.size() - consumed < length + 2) break;
                try {
                    Reader packet{std::span(buffer.data() + consumed + 2, length)};
                    receive(packet);
                    if (!packet.done()) throw std::runtime_error("Ungültige Nachricht");
                } catch (const std::runtime_error&) {
                    failed = true;
                    return;
                }
                consumed += length + 2;
                if (failed || closing) return;
            }
            buffer.erase(buffer.begin(), buffer.begin() + consumed);
        }
    }
};

void sendTo(const net::Socket& socket, const sockaddr_in& address, const Bytes& packet) {
    if (!socket) return;
    ::sendto(socket.get(), reinterpret_cast<const char*>(packet.data()), static_cast<int>(packet.size()), 0,
             reinterpret_cast<const sockaddr*>(&address), sizeof(address));
}
template<class Receive>
void datagrams(const net::Socket& socket, Receive receive) {
    if (!socket) return;
    for (int i = 0; i < 128; ++i) {
        sockaddr_in from{};
        net::Length length = sizeof(from);
        std::array<uint8_t, 1400> bytes{};
        int amount = recvfrom(socket.get(), reinterpret_cast<char*>(bytes.data()), static_cast<int>(bytes.size()), 0,
                              reinterpret_cast<sockaddr*>(&from), &length);
        if (amount < 0) return;
        try {
            Reader in{std::span(bytes.data(), static_cast<size_t>(amount))};
            if (in.u32() == magic) receive(from, in);
        } catch (const std::runtime_error&) {}
    }
}

Writer message(Type type) { Writer out; out.packet(type); return out; }
Writer datagram(Type type) { Writer out; out.u32(magic); out.packet(type); return out; }
std::string withPort(uint32_t address, uint16_t port) {
    std::string text = net::addressText(address);
    if (port != gamePort) text += ":" + std::to_string(port);
    return text;
}
std::optional<sockaddr_in> parseAddress(const std::string& value) {
    auto colon = value.find(':');
    int port = gamePort;
    if (colon != std::string::npos) {
        auto [end, error] = std::from_chars(value.data() + colon + 1, value.data() + value.size(), port);
        if (error != std::errc{} || end != value.data() + value.size() || port < 1 || port > 65535) return {};
    }
    auto address = net::endpoint(INADDR_ANY, static_cast<uint16_t>(port));
    if (inet_pton(AF_INET, value.substr(0, colon).c_str(), &address.sin_addr) != 1) return {};
    return address;
}
}

struct Session::Impl {
    ScreenState screen{ScreenState::Offline};
    bool owner{}, offlineHost{}, scanning{};
    uint16_t port{gamePort}, discovery{discoveryPort};
    int capacity{maxPlayers}, target{};
    Difficulty difficulty{Difficulty::Normal};
    uint32_t ownId{}, nextId{2}, round{}, snapshotSequence{}, receivedSequence{};
    std::string name, error;
    uint8_t ownAvatar{};
    std::vector<Member> people, participants;
    std::vector<Listing> offers;
    Game game;
    Arena view;
    Prediction prediction;
    LocalMotion motion;
    RemoteMotion others;
    net::Socket listener, search, advertisement, realtime;
    Link server;
    std::vector<Link> clients;
    std::optional<int> ping;
    std::chrono::steady_clock::time_point heartbeatSent{};
    double now{}, accumulator{}, nextSearch{}, nextHeartbeat{}, nextRegistration{};
    std::mt19937 rng{std::random_device{}()};
    Input localInput;
    uint32_t assemblySeq{};
    std::vector<Bytes> chunks;

    Member* member(uint32_t id) {
        auto iter = std::ranges::find(people, id, &Member::id);
        return iter == people.end() ? nullptr : &*iter;
    }

    void clear() {
#ifdef __EMSCRIPTEN__
        browserClose();
#endif
        ping.reset();
        heartbeatSent={};
        listener.reset(); search.reset(); advertisement.reset(); realtime.reset();
        clients.clear(); server = {};
        people.clear(); participants.clear(); offers.clear();
        owner = offlineHost = scanning = false;
        screen = ScreenState::Offline;
        ownId = round = snapshotSequence = receivedSequence = assemblySeq = 0;
        nextId = 2; capacity = maxPlayers; target = 0; difficulty = Difficulty::Normal;
        chunks.clear(); accumulator = 0;
        view = {}; game = {}; prediction={}; motion={}; others={}; localInput = {};
    }

    void broadcast(const Writer& out) {
        for (Link& link : clients) if (link.id) link.queue(out);
    }

    Writer lobbyMessage() const {
        auto out = message(Lobby);
        out.u8(capacity); out.u8(target); out.u8(screen == ScreenState::Lobby);
        out.u8(static_cast<uint8_t>(difficulty));
        wire::members(out, people);
        return out;
    }

    Writer roundMessage() const {
        auto out = message(Round);
        out.u32(round);
        wire::members(out, participants);
        return out;
    }

    Writer endMessage() const {
        auto out = message(MatchEnd);
        out.u32(game.arena.winner);
        snapshot(out, game.arena);
        return out;
    }

    void refuse(Link& link, const std::string& cause) {
        auto out = message(Refused);
        out.text(cause);
        link.queue(std::move(out));
        link.closing = true;
    }

    void hostPacket(Link& link, Reader& in) {
        auto type = in.u8();
        if (type == Hello && !link.id) {
            auto versionReceived = in.u16();
            auto nickname = wire::nickname(in.text());
            uint8_t avatar = in.u8();
            if (!in.done()) throw std::runtime_error("Ungültiger Beitritt");
            if (versionReceived != version) { refuse(link, "Diese Lobby verwendet eine andere Spielversion."); return; }
            if (nickname.empty() || avatar >= 8) { refuse(link, "Der Nickname ist ungültig."); return; }
            if (people.size() >= static_cast<size_t>(capacity)) { refuse(link, "Diese Lobby ist voll."); return; }
            link.id = nextId++;
            link.token = static_cast<uint32_t>(rng()) | 1u;
            people.push_back({link.id, nickname, avatar});
            auto out = message(Accepted);
            out.u32(link.id); out.u32(link.token);
            link.queue(std::move(out));
            broadcast(lobbyMessage());
            if (screen != ScreenState::Lobby) {
                link.queue(roundMessage());
                if (screen == ScreenState::Result) link.queue(endMessage());
            }
            return;
        }
        if (!link.id) throw std::runtime_error("Beitritt erforderlich");
        if (type == Heartbeat) {
            link.pingMs = in.u16();
            if (auto* f = game.arena.find(link.id)) f->pingMs = link.pingMs;
            link.queue(message(Heartbeat));
        } else if (type == SetReady) {
            bool value = in.u8() != 0;
            if (screen == ScreenState::Lobby) {
                member(link.id)->ready = value;
                broadcast(lobbyMessage());
            }
        } else if (type == SetAvatar) {
            auto value = in.u8();
            if (value >= 8) throw std::runtime_error("Ungültige Figur");
            if (screen == ScreenState::Lobby) {
                member(link.id)->avatar = value;
                broadcast(lobbyMessage());
            }
        } else if (type == InputState) {
            auto forRound = in.u32();
            Input input{static_cast<Direction>(in.u8()), in.u8() != 0, in.u8() != 0, in.u32()};
            if (input.direction > DownRight) throw std::runtime_error("Ungültige Eingabe");
            if (forRound == round && screen == ScreenState::Playing) link.inputs.receive(input);
        } else {
            throw std::runtime_error("Unbekannte Nachricht");
        }
    }

    void receiveSnapshot(Arena next) {
        if (next.round != round || (view.round == round && next.tick < view.tick)) return;
        view = std::move(next);
        prediction.accept(view,ownId,motion);
        others.accept(view);
    }

    void clientPacket(Reader& in) {
        auto type = in.u8();
        if (type == Accepted) {
            ownId = in.u32(); server.token = in.u32();
            screen = ScreenState::Lobby;
            nextRegistration = nextHeartbeat = now;
        } else if (type == Refused) {
            error = in.text();
            server.failed = true;
        } else if (type == Lobby) {
            capacity = in.u8(); target = in.u8();
            bool waiting = in.u8() != 0;
            auto botLevel = in.u8();
            if (botLevel > static_cast<uint8_t>(Difficulty::Hard)) throw std::runtime_error("Ungültige Bot-Stufe");
            difficulty = static_cast<Difficulty>(botLevel);
            people = wire::members(in);
            if (capacity < 2 || capacity > maxPlayers || target > capacity || people.size() > static_cast<size_t>(capacity))
                throw std::runtime_error("Ungültige Lobby");
            if (waiting) { screen = ScreenState::Lobby; view = {}; prediction={}; motion={}; others={}; }
        } else if (type == Round) {
            round = in.u32();
            participants = wire::members(in);
            view = {}; prediction={}; motion={}; others={}; localInput = {};
            accumulator = 0;
            screen = ScreenState::Playing;
        } else if (type == Snapshot && screen == ScreenState::Playing) {
            receiveSnapshot(snapshot(in));
        } else if (type == MatchEnd) {
            auto winner = in.u32();
            auto final = snapshot(in);
            if (final.round == round) {
                final.finished = true;
                final.winner = winner;
                receiveSnapshot(std::move(final));
                screen = ScreenState::Result;
            }
        } else if (type == Heartbeat) {
            if (heartbeatSent != std::chrono::steady_clock::time_point{}) {
                auto delay = std::chrono::steady_clock::now() - heartbeatSent;
                ping = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(delay).count());
                heartbeatSent = {};
            }
        } else {
            throw std::runtime_error("Unbekannte Nachricht");
        }
    }

    void hostNetwork() {
        if (offlineHost) return;
        for (int attempt = 0; attempt < 16; ++attempt) {
            sockaddr_in address{};
            net::Length length = sizeof(address);
            net::Socket accepted(accept(listener.get(), reinterpret_cast<sockaddr*>(&address), &length));
            if (!accepted) break;
            if (clients.size() >= maxPlayers + 12 || !net::nonblocking(accepted.get())) continue;
            net::option(accepted.get(), IPPROTO_TCP, TCP_NODELAY, 1);
            Link link;
            link.socket = std::move(accepted);
            link.peer = address;
            link.lastSeen = now;
            clients.push_back(std::move(link));
        }
        for (Link& link : clients) {
            link.read(now, [&](Reader& in) { hostPacket(link, in); });
            if (now - link.lastSeen > 8) link.failed = true;
        }
        bool changed = false;
        std::erase_if(clients, [&](const Link& link) {
            if (!link.failed) return false;
            if (link.id) {
                std::erase_if(people, [&](const Member& member) { return member.id == link.id; });
                game.remove(link.id);
                changed = true;
            }
            return true;
        });
        if (changed) broadcast(lobbyMessage());

        datagrams(realtime, [&](const sockaddr_in& from, Reader& in) {
            if (in.u8() != Register) return;
            uint32_t id = in.u32(), token = in.u32();
            if (!in.done()) return;
            auto link = std::ranges::find(clients, id, &Link::id);
            if (link == clients.end() || !id || link->token != token ||
                link->peer.sin_addr.s_addr != from.sin_addr.s_addr) return;
            // Keep a brief overlap for TCP fallback during transport changes.
            link->datagram = from;
            link->udpSeen = now;
        });
        datagrams(advertisement, [&](const sockaddr_in& from, Reader& in) {
            if (in.u8() != Query || !in.done()) return;
            auto out = datagram(Offer);
            out.u16(version); out.u16(port); out.text(name);
            out.u8(static_cast<unsigned>(people.size())); out.u8(target); out.u8(capacity);
            out.u8(screen != ScreenState::Lobby);
            sendTo(advertisement, from, out.data);
        });
    }

    void discover() {
        if (!scanning || !search) return;
        if (now >= nextSearch) {
            nextSearch = now + 1;
            auto out = datagram(Query);
            for (auto adapter : net::interfaces()) sendTo(search, net::endpoint(adapter.broadcast, discovery), out.data);
            sendTo(search, net::endpoint(INADDR_BROADCAST, discovery), out.data);
            sendTo(search, net::endpoint(htonl(INADDR_LOOPBACK), discovery), out.data);
        }
        datagrams(search, [&](const sockaddr_in& from, Reader& in) {
            if (in.u8() != Offer) return;
            auto revision = in.u16();
            auto portFound = in.u16();
            auto label = wire::nickname(in.text());
            int occupants = in.u8(), targetFound = in.u8(), limitFound = in.u8();
            bool playing = in.u8() != 0;
            if (!in.done() || !portFound || label.empty() || limitFound < 2 || limitFound > maxPlayers ||
                occupants > limitFound || targetFound > limitFound) return;
            Listing entry{withPort(from.sin_addr.s_addr, portFound), label, portFound,
                          occupants, targetFound, limitFound, playing, revision == version, now};
            auto old = std::ranges::find(offers, entry.address, &Listing::address);
            if (old == offers.end() && offers.size() < 64) offers.push_back(std::move(entry));
            else if (old != offers.end()) *old = std::move(entry);
        });
        std::erase_if(offers, [&](const Listing& item) { return now - item.seen > 3.5; });
    }

    void clientNetwork() {
#ifdef __EMSCRIPTEN__
        if (screen==ScreenState::Offline) return;
#else
        if (!server.socket) return;
#endif
        server.read(now, [&](Reader& in) { clientPacket(in); });
        if (server.failed || now - server.lastSeen > (ownId ? 8.0 : 4.0)) {
            if (error.empty()) error = ownId ? "Verbindung zum Host getrennt." : "Host nicht erreichbar. IP, Port und Firewall prüfen.";
            clear();
            return;
        }
        if (!ownId) return;
        if (now >= nextHeartbeat && heartbeatSent == std::chrono::steady_clock::time_point{}) {
            heartbeatSent = std::chrono::steady_clock::now();
            nextHeartbeat = now + 1;
            auto heartbeat = message(Heartbeat);
            heartbeat.u16(ping ? std::clamp(*ping, 0, 65534) : UINT16_MAX);
            server.queue(std::move(heartbeat));
        }
#ifdef __EMSCRIPTEN__
        return;
#endif
        if (now >= nextRegistration) {
            nextRegistration = now + 0.6;
            // If UDP disappears, stop registering briefly so the host resumes TCP snapshots.
            if (screen != ScreenState::Playing || now - server.udpSeen < 1.8 || now - server.udpSeen > 5.0) {
                auto out = datagram(Register);
                out.u32(ownId); out.u32(server.token);
                sendTo(realtime, server.peer, out.data);
            }
        }
        datagrams(realtime, [&](const sockaddr_in& from, Reader& in) {
            if (in.u8() != Chunk || from.sin_addr.s_addr != server.peer.sin_addr.s_addr ||
                from.sin_port != server.peer.sin_port || in.u32() != server.token) return;
            auto sequence = in.u32();
            size_t count = in.u8(), index = in.u8();
            if (screen != ScreenState::Playing || sequence <= receivedSequence ||
                sequence < assemblySeq || count == 0 || count > 16 || index >= count ||
                in.data.size() - in.cursor > chunkSize || in.done()) return;
            if (sequence != assemblySeq) { chunks.assign(count, {}); assemblySeq = sequence; }
            if (chunks.size() != count) return;
            chunks[index].assign(in.data.begin() + in.cursor, in.data.end());
            if (std::ranges::any_of(chunks, [](const Bytes& part) { return part.empty(); })) return;
            Bytes data;
            for (auto& part : chunks) data.insert(data.end(), part.begin(), part.end());
            Reader combined{data};
            Arena next = snapshot(combined);
            if (!combined.done() || next.round != round) return;
            receiveSnapshot(std::move(next));
            receivedSequence = sequence;
            server.udpSeen = now;
        });
    }

    void sendSnapshot() {
        if (clients.empty()) return;
        auto out = message(Snapshot);
        snapshot(out, game.arena);
        size_t length = out.data.size() - 1;
        size_t count = (length + chunkSize - 1) / chunkSize;
        ++snapshotSequence;
        for (Link& link : clients) {
            if (!link.id) continue;
            if (now - link.udpSeen > 1.35) {
                link.queue(out, true);
                continue;
            }
            for (size_t index = 0; index < count; ++index) {
                auto chunk = datagram(Chunk);
                chunk.u32(link.token); chunk.u32(snapshotSequence); chunk.u8(static_cast<unsigned>(count));
                chunk.u8(static_cast<unsigned>(index));
                size_t offset = 1 + index * chunkSize;
                size_t end = std::min(offset + chunkSize, out.data.size());
                chunk.data.insert(chunk.data.end(), out.data.begin() + offset, out.data.begin() + end);
                sendTo(realtime, link.datagram, chunk.data);
            }
        }
    }

    void simulation() {
        if (screen != ScreenState::Playing) return;
        if (!owner) {
            ++localInput.sequence;
            if (view.tick>=0) prediction.step(localInput,motion);
            auto out = message(InputState);
            out.u32(round); out.u8(localInput.direction); out.u8(localInput.bomb);
            out.u8(localInput.remote); out.u32(localInput.sequence);
            server.queue(std::move(out));
            localInput.bomb = localInput.remote = false;
            return;
        }
        std::vector<Input> inputs(participants.size());
        for (size_t i = 0; i < participants.size(); ++i) {
            uint32_t id = participants[i].id;
            if (id == ownId) inputs[i] = localInput;
            else if (auto link = std::ranges::find(clients, id, &Link::id); link != clients.end()) {
                inputs[i] = link->inputs.next();
            }
        }
        localInput.bomb = localInput.remote = false;
        auto& arena=game.arena;
        const Fighter before=*arena.find(ownId);
        auto planted=arena.planted, exploded=arena.exploded;
        game.step(inputs);
        motion.step(before,*arena.find(ownId));
        if (game.arena.finished) {
            screen = ScreenState::Result;
            broadcast(endMessage());
        } else if (arena.tick % 3 == 0 || arena.planted!=planted || arena.exploded!=exploded) {
            sendSnapshot();
        }
    }
};

Session::Session(uint16_t discovery) : p(std::make_unique<Impl>()) {
    p->discovery=discovery;
#ifdef _WIN32
    WSADATA info{};
    WSAStartup(MAKEWORD(2, 2), &info);
#endif
}
Session::~Session() {
    p.reset();
#ifdef _WIN32
    WSACleanup();
#endif
}

bool Session::local(std::string name, uint8_t avatar, int limit) {
    leave();
    p->name = wire::nickname(std::move(name));
    if (p->name.empty()) { p->error = "Bitte einen Nickname eingeben."; return false; }
    p->ownAvatar = static_cast<uint8_t>(avatar % 8);
    p->ownId = 1;
    p->owner = p->offlineHost = true;
    p->capacity = std::clamp(limit, 2, maxPlayers);
    p->target = std::min(4, p->capacity);
    p->screen = ScreenState::Lobby;
    p->people.push_back({1, p->name, p->ownAvatar, true, false});
    return true;
}

bool Session::host(std::string name, uint8_t avatar, int limit, uint16_t port) {
    if (!local(std::move(name), avatar, limit)) return false;
    p->port = port;
    p->offlineHost = false;
    p->target = 0;
    p->listener = net::open(SOCK_STREAM);
#ifndef _WIN32
    if (p->listener) net::option(p->listener.get(), SOL_SOCKET, SO_REUSEADDR, 1);
#endif
    if (!p->listener || !net::bind(p->listener, port) ||
        listen(p->listener.get(), maxPlayers + 12) != 0) {
        p->clear();
        p->error = "Hosting fehlgeschlagen. Der Spielport ist möglicherweise belegt.";
        return false;
    }
    p->realtime = net::open(SOCK_DGRAM);
    if (p->realtime && !net::bind(p->realtime, port)) p->realtime.reset();
    p->advertisement = net::open(SOCK_DGRAM);
    if (p->advertisement && !net::bind(p->advertisement, p->discovery)) {
        p->advertisement.reset();
        p->error = "LAN-Suche nicht verfügbar. Beitritt per IP ist möglich.";
    }
    return true;
}

bool Session::join(const std::string& address, std::string name, uint8_t avatar) {
    leave();
#ifdef __EMSCRIPTEN__
    name = wire::nickname(std::move(name));
    if (name.empty()) return false;
    Link& link = p->server;
    link.lastSeen = p->now;
    browserConnect();
    p->screen = ScreenState::Connecting;
#else
    auto destination = parseAddress(address);
    name = wire::nickname(std::move(name));
    if (!destination) { p->error = "Bitte eine IPv4-Adresse oder IPv4-Adresse:Port eingeben."; return false; }
    if (name.empty()) { p->error = "Bitte einen Nickname eingeben."; return false; }
    Link& link = p->server;
    link.socket = net::open(SOCK_STREAM);
    if (!link.socket) { p->error = "Netzwerkverbindung konnte nicht geöffnet werden."; return false; }
    link.peer = *destination;
    link.lastSeen = p->now;
    int result = connect(link.socket.get(), reinterpret_cast<const sockaddr*>(&link.peer), sizeof(link.peer));
    if (result != 0 && !net::blocked()) {
        link.socket.reset();
        p->error = "Host nicht erreichbar. IP und Port prüfen.";
        return false;
    }
    link.connecting = result != 0;
    p->screen = ScreenState::Connecting;
    p->realtime = net::open(SOCK_DGRAM);
#endif
    auto out = message(Hello);
    out.u16(version); out.text(name); out.u8(avatar % 8);
    link.queue(std::move(out));
    return true;
}

void Session::leave() {
    p->clear();
    p->error.clear();
}
void Session::update(double dt, Direction direction, bool bomb, bool remote) {
    p->now += dt;
    p->motion.update(dt);
    p->others.update(dt);
    p->discover();
    if (p->owner) p->hostNetwork();
    else p->clientNetwork();
    if (p->screen == ScreenState::Playing) {
        p->localInput.direction = direction;
        p->localInput.bomb |= bomb;
        p->localInput.remote |= remote;
        p->accumulator += std::min(dt, 0.12);
        while (p->accumulator >= 1.0 / tickRate && p->screen == ScreenState::Playing) {
            p->simulation();
            p->accumulator -= 1.0 / tickRate;
        }
    }
    for (Link& link : p->clients) link.flush();
#ifdef __EMSCRIPTEN__
    if (!p->owner && p->screen!=ScreenState::Offline) p->server.flush();
#else
    if (p->server.socket) p->server.flush();
#endif
}

void Session::scan(bool enabled) {
    if (enabled == p->scanning) return;
    p->scanning = enabled;
    if (!enabled) { p->search.reset(); p->offers.clear(); return; }
    p->search = net::open(SOCK_DGRAM, true);
    p->nextSearch = p->now;
}
void Session::ready() {
    if (p->screen != ScreenState::Lobby || p->owner) return;
    if (auto* own = p->member(p->ownId)) {
        auto out = message(SetReady);
        out.u8(!own->ready);
        p->server.queue(std::move(out));
    }
}
void Session::avatar(uint8_t value) {
    if (p->screen != ScreenState::Lobby || value >= 8) return;
    if (p->owner) {
        p->people.front().avatar = value;
        p->broadcast(p->lobbyMessage());
    } else {
        auto out = message(SetAvatar); out.u8(value);
        p->server.queue(std::move(out));
    }
}
void Session::setTarget(int target) {
    if (!p->owner || p->screen != ScreenState::Lobby) return;
    int minimum = p->offlineHost ? 2 : 0;
    p->target = target <= 0 && !minimum ? 0 : std::clamp(target, 2, p->capacity);
    p->broadcast(p->lobbyMessage());
}
void Session::setDifficulty(Difficulty difficulty) {
    if (!p->owner || p->screen != ScreenState::Lobby || difficulty > Difficulty::Hard || difficulty == p->difficulty) return;
    p->difficulty = difficulty;
    p->broadcast(p->lobbyMessage());
}
Difficulty Session::difficulty() const { return p->difficulty; }
bool Session::canStart() const {
    return p->owner && p->screen == ScreenState::Lobby &&
           (p->target >= 2 || p->people.size() >= 2) &&
           std::ranges::all_of(p->people, &Member::ready);
}
bool Session::start(GameOptions options) {
    if (!canStart()) return false;
    p->participants = p->people;
    int count = botCount(p->target, static_cast<int>(p->people.size()));
    for (int i = 0; i < count; ++i)
        p->participants.push_back({firstBot + static_cast<uint32_t>(i), "Bot " + std::to_string(i + 1),
                                   static_cast<uint8_t>((i + p->people.size()) % 8), true, true});
    p->game.start(++p->round, p->participants, static_cast<uint32_t>(p->rng()), p->difficulty, options);
    p->accumulator = 0; p->localInput = {}; p->motion={};
    for (Link& link : p->clients) {
        link.inputs = {};
        if (auto* f = p->game.arena.find(link.id)) f->pingMs = link.pingMs;
    }
    p->screen = ScreenState::Playing;
    p->broadcast(p->roundMessage());
    p->sendSnapshot();
    return true;
}
void Session::lobby() {
    if (!p->owner || p->screen != ScreenState::Result) return;
    p->screen = ScreenState::Lobby;
    p->broadcast(p->lobbyMessage());
}
ScreenState Session::state() const { return p->screen; }
bool Session::hosting() const { return p->owner; }
int Session::limit() const { return p->capacity; }
int Session::target() const { return p->target; }
std::optional<int> Session::pingMs() const { return p->ping; }
uint32_t Session::localId() const { return p->ownId; }
const std::string& Session::error() const { return p->error; }
const std::vector<Member>& Session::members() const { return p->people; }
const std::vector<Member>& Session::roundMembers() const { return p->participants; }
const std::vector<Listing>& Session::games() const { return p->offers; }
const Arena& Session::arena() const { return p->owner ? p->game.arena : p->view; }
const Fighter* Session::localFighter() const {
    return p->owner ? p->game.arena.find(p->ownId) : p->prediction.fighter();
}
std::vector<Fighter> Session::displayedFighters() const {
    auto visible=arena().fighters;
    if (arena().finished) return visible;
    if (!p->owner) p->others.apply(visible,p->ownId);
    if (auto* f=localFighter()) {
        auto it=std::ranges::find(visible,f->id,&Fighter::id);
        if (it!=visible.end()) *it=p->motion.render(*f,std::clamp(p->accumulator*tickRate,0.0,1.0));
    }
    return visible;
}
std::span<const Bomb> Session::pendingBombs() const {
    return p->prediction.pendingBombs();
}
std::vector<std::string> Session::addresses() const {
    if (!p->owner || p->offlineHost) return {};
    std::vector<std::string> addresses;
    for (auto adapter : net::interfaces()) addresses.push_back(withPort(adapter.address, p->port));
    if (addresses.empty()) addresses.push_back(withPort(htonl(INADDR_LOOPBACK), p->port));
    std::ranges::sort(addresses);
    addresses.erase(std::unique(addresses.begin(), addresses.end()), addresses.end());
    return addresses;
}
}
