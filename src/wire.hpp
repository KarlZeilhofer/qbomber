#pragma once

#include "game.hpp"
#include <algorithm>
#include <span>
#include <stdexcept>

namespace qb::wire {
using Bytes = std::vector<uint8_t>;
constexpr uint16_t version = 6;
// Protocol v6 encodes tick zero as 180. Keep older LAN clients in sync.
constexpr int tickOffset = 180;
constexpr uint32_t magic = 0x51424f4d;
enum Type : uint8_t { Hello = 1, Accepted, Refused, Lobby, Round, Snapshot, InputState,
                      SetReady, SetAvatar, MatchEnd, Query, Offer, Register, Chunk, Heartbeat };

struct Writer {
    Bytes data;
    void u8(unsigned value) { data.push_back(static_cast<uint8_t>(value)); }
    void u16(unsigned value) { u8(value >> 8); u8(value); }
    void u32(uint32_t value) { u16(value >> 16); u16(value); }
    void text(const std::string& value) {
        u8(static_cast<unsigned>(std::min<size_t>(value.size(), 255)));
        data.insert(data.end(), value.begin(), value.begin() + std::min<size_t>(value.size(), 255));
    }
    void cell(Cell c) { u8(c.x); u8(c.y); }
    void packet(Type type) { u8(type); }
};

struct Reader {
    std::span<const uint8_t> data;
    size_t cursor{};
    void require(size_t length) const {
        if (length > data.size() - cursor) throw std::runtime_error("Unvollständige Nachricht");
    }
    uint8_t u8() { require(1); return data[cursor++]; }
    uint16_t u16() { auto hi = u8(); return static_cast<uint16_t>(hi * 256 + u8()); }
    uint32_t u32() { uint32_t hi = u16(); return (hi << 16) | u16(); }
    std::string text() {
        size_t length = u8();
        require(length);
        std::string value(reinterpret_cast<const char*>(data.data() + cursor), length);
        cursor += length;
        return value;
    }
    Cell cell() { return {u8(), u8()}; }
    bool done() const { return cursor == data.size(); }
};

inline std::string nickname(std::string name) {
    if (name.size() > 40) name.resize(40);
    std::erase_if(name, [](unsigned char ch) { return ch < 32 || ch == 127; });
    auto first = name.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    return name.substr(first, name.find_last_not_of(' ') - first + 1);
}

inline void members(Writer& out, const std::vector<Member>& members) {
    out.u8(static_cast<unsigned>(members.size()));
    for (const Member& member : members) {
        out.u32(member.id);
        out.text(member.name);
        out.u8(member.avatar);
        out.u8(member.ready);
        out.u8(member.bot);
    }
}
inline std::vector<Member> members(Reader& in) {
    std::vector<Member> list;
    auto count = in.u8();
    if (count > maxPlayers) throw std::runtime_error("Ungültige Spielerliste");
    for (int i = 0; i < count; ++i) {
        Member member{in.u32(), in.text(), in.u8(), in.u8() != 0, in.u8() != 0};
        if (!member.id || member.avatar >= 8 ||
            std::ranges::find(list, member.id, &Member::id) != list.end())
            throw std::runtime_error("Ungültige Spielfigur");
        list.push_back(std::move(member));
    }
    return list;
}

inline void snapshot(Writer& out, const Arena& a) {
    out.u32(a.round);
    out.u16(a.tick + tickOffset);
    out.u32(a.planted);
    out.u32(a.exploded);
    out.u8(a.width);
    out.u8(a.height);
    for (size_t i = 0; i < a.tiles.size(); i += 2) {
        unsigned tile = a.tiles[i];
        if (i + 1 < a.tiles.size()) tile |= static_cast<unsigned>(a.tiles[i+1]) << 4;
        out.u8(tile);
    }
    out.u8(static_cast<unsigned>(a.fighters.size()));
    for (const Fighter& f : a.fighters) {
        out.u32(f.id); out.u16(f.x); out.u16(f.y);
        out.u8(f.avatar); out.u8(f.capacity); out.u8(f.speed);
        out.u8(f.range); out.u8(f.alive | (f.remote << 1) | (f.tunnelLock << 2) | (f.moving << 3) | (f.upgraded << 4) | (f.kick << 5) | (f.vault << 6));
        out.u32(f.inputSequence); out.u8(f.facing); out.u16(f.pickupSerial); out.u8(f.pickup);
        out.u32(f.score.kills); out.u32(f.score.suicides); out.u32(f.score.wins); out.u16(f.pingMs);
    }
    out.u16(static_cast<unsigned>(a.bombs.size()));
    for (const Bomb& bomb : a.bombs) {
        out.u32(bomb.owner); out.cell(bomb.cell); out.u8(bomb.fuse); out.u8(bomb.reach);
        out.u8(bomb.motion | (bomb.jumping << 3) | (bomb.glide << 4) | (bomb.vault << 5));
        out.u8(bomb.phase);
    }
    out.u16(static_cast<unsigned>(a.flames.size()));
    for (const Flame& flame : a.flames) { out.cell(flame.cell); out.u8(flame.life); out.u8(flame.links | (flame.distance << 4)); }
}

inline Arena snapshot(Reader& in) {
    Arena a;
    a.round = in.u32();
    a.tick = in.u16() - tickOffset;
    a.planted = in.u32(); a.exploded = in.u32();
    a.width = in.u8(); a.height = in.u8();
    if (a.width < 3 || a.height < 3 || a.width > maxSide || a.height > maxSide || a.tick > roundTicks)
        throw std::runtime_error("Ungültige Arena");
    auto tileCount = static_cast<size_t>(a.width * a.height);
    a.tiles.reserve(tileCount);
    while (a.tiles.size() < tileCount) {
        auto packed = in.u8();
        if ((packed & 15) > Vault || (packed >> 4) > Vault) throw std::runtime_error("Ungültiges Feld");
        a.tiles.push_back(static_cast<Tile>(packed & 15));
        if (a.tiles.size() < tileCount) a.tiles.push_back(static_cast<Tile>(packed >> 4));
    }
    int fighters = in.u8();
    if (fighters > maxPlayers) throw std::runtime_error("Ungültige Spielerzahl");
    while (fighters-- > 0) {
        Fighter f;
        f.id = in.u32(); f.x = in.u16(); f.y = in.u16();
        f.avatar = in.u8(); f.capacity = in.u8(); f.speed = in.u8();
        f.range = in.u8();
        auto flags = in.u8();
        f.alive = (flags & 1) != 0; f.remote = (flags & 2) != 0;
        f.tunnelLock = (flags & 4) != 0; f.moving = (flags & 8) != 0; f.upgraded = (flags & 16) != 0;
        f.kick = flags & 32; f.vault = flags & 64;
        f.inputSequence = in.u32(); f.facing = static_cast<Direction>(in.u8());
        f.pickupSerial = in.u16(); f.pickup = static_cast<Tile>(in.u8());
        f.score = {in.u32(), in.u32(), in.u32()}; f.pingMs = in.u16();
        if (!a.inside(standing(f)) || f.avatar >= 8 || f.facing > Right || f.speed > 4 ||
            f.capacity < 1 || f.capacity > 5 || f.range < 2 || f.range > 7 ||
            (f.pickup != Floor && (f.pickup < ExtraBomb || f.pickup > Vault)))
            throw std::runtime_error("Ungültige Position");
        a.fighters.push_back(f);
    }
    size_t bombs = in.u16();
    if (bombs > tileCount) throw std::runtime_error("Ungültige Bombenzahl");
    while (bombs-- > 0) {
        Bomb bomb{in.u32(), in.cell(), in.u8(), in.u8()};
        auto motion=in.u8();
        bomb.motion=static_cast<Direction>(motion & 7);
        bomb.jumping=motion & 8; bomb.glide=motion & 16; bomb.vault=motion & 32;
        bomb.phase=in.u8();
        if (bomb.motion>Right || bomb.phase>=bomb.duration() || !a.inside(bomb.destination()) ||
            !a.inside(bomb.cell)) throw std::runtime_error("Ungültige Bombe");
        a.bombs.push_back(bomb);
    }
    size_t flames = in.u16();
    if (flames > tileCount) throw std::runtime_error("Ungültige Explosionszahl");
    while (flames-- > 0) {
        Flame flame{in.cell(), in.u8()};
        auto shape = in.u8();
        flame.links = shape & 15;
        flame.distance = shape >> 4;
        if (flame.distance>7 || flame.life>28 || !a.inside(flame.cell)) throw std::runtime_error("Ungültige Explosion");
        a.flames.push_back(flame);
    }
    return a;
}
}
