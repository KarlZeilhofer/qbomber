#pragma once

#include "game.hpp"
#include <memory>
#include <span>

namespace qb {
constexpr uint16_t gamePort = 27640;
constexpr uint16_t discoveryPort = 27641;

enum class ScreenState : uint8_t { Offline, Connecting, Lobby, Playing, Result };
struct Listing {
    std::string address, name;
    uint16_t port{};
    int humans{}, target{}, limit{};
    bool inProgress{}, compatible{};
    double seen{};
};

class Session {
public:
    explicit Session(uint16_t discovery = discoveryPort);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    bool host(std::string name, uint8_t avatar, int limit = maxPlayers, uint16_t port = gamePort);
    bool local(std::string name, uint8_t avatar, int limit = maxPlayers);
    bool join(const std::string& address, std::string name, uint8_t avatar);
    void leave();
    void update(double dt, Direction direction = Idle, bool bomb = false, bool remote = false);
    void scan(bool enabled);
    void ready();
    void avatar(uint8_t value);
    void setTarget(int target);
    void setDifficulty(Difficulty difficulty);
    Difficulty difficulty() const;
    bool start(GameOptions options = {});
    void lobby();

    ScreenState state() const;
    bool hosting() const;
    bool canStart() const;
    int limit() const;
    int target() const;
    uint32_t localId() const;
    std::optional<int> pingMs() const;
    const std::string& error() const;
    const std::vector<Member>& members() const;
    const std::vector<Member>& roundMembers() const;
    const std::vector<Listing>& games() const;
    const Arena& arena() const;
    const Fighter* localFighter() const;
    std::vector<Fighter> displayedFighters() const;
    std::span<const Bomb> pendingBombs() const;
    std::vector<std::string> addresses() const;

private:
    struct Impl;
    std::unique_ptr<Impl> p;
};
}
