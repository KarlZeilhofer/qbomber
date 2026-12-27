#pragma once

#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace qb {
constexpr int tickRate = 60;
constexpr int roundTicks = 120 * tickRate;
constexpr int maxPlayers = 64;
constexpr int maxSide = 35;
constexpr int tileUnits = 1024;
enum Direction : uint8_t { Idle, Up, Down, Left, Right, UpLeft, UpRight, DownLeft, DownRight };
enum class Difficulty : uint8_t { Easy, Normal, Hard };
enum Tile : uint8_t { Floor, Wall, Crate, TunnelA, TunnelB, TunnelC, TunnelD, TunnelE, TunnelF, TunnelG, TunnelH, TunnelI, TunnelJ, TunnelK, TunnelL, TunnelM, TunnelN, TunnelO, TunnelP, ExtraBomb, Speed, Range, Remote, Kick, Vault, Gas };
constexpr bool isTunnel(Tile t) { return t>=TunnelA && t<=TunnelP; }
constexpr int gasTicks = 5 * tickRate;
constexpr int gasRadius = 3;
struct GameOptions {
    bool dropLoot{true};
    int tunnelPercent{25};
};
struct Cell {
    int x{}, y{};
    bool operator==(const Cell&) const = default;
};
struct Input {
    Direction direction{};
    bool bomb{}, remote{};
    uint32_t sequence{};
};
struct Member {
    uint32_t id{};
    std::string name;
    uint8_t avatar{};
    bool ready{}, bot{};
};
struct Score { uint32_t kills{}, suicides{}, wins{}; };
struct Fighter {
    uint32_t id{};
    int x{}, y{};
    uint8_t avatar{}, capacity{1}, speed{}, range{2};
    bool alive{true}, remote{}, tunnelLock{}, moving{};
    uint16_t pickupSerial{};
    Tile pickup{Floor};
    bool upgraded{};
    uint32_t inputSequence{};
    Direction facing{Down};
    bool kick{}, vault{}, gas{};
    Score score;
    uint16_t pingMs{UINT16_MAX};
};
struct Bomb {
    uint32_t owner{};
    Cell cell{};
    int fuse{}, reach{};
    Direction motion{Idle};
    uint8_t phase{};
    bool jumping{}, glide{}, vault{}, gas{}, longFuse{};
    int duration() const { return jumping ? 16 : 8; }
    int stride() const { return jumping ? 2 : 1; }
    bool crossed() const { return phase >= duration()/2; }
    Cell destination() const;
};
enum FlameLink : uint8_t { North=1, South=2, West=4, East=8 };
struct Flame {
    Cell cell{};
    int life{};
    uint8_t links{}, distance{};
    uint32_t owner{}; // Only the host resolves damage.
};
struct Arena {
    uint32_t round{}, planted{}, exploded{};
    int width{}, height{}, tick{};
    bool finished{};
    uint32_t winner{};
    std::vector<Tile> tiles;
    std::vector<Fighter> fighters;
    std::vector<Bomb> bombs;
    std::vector<Flame> flames;

    bool inside(Cell c) const;
    Tile at(Cell c) const;
    void put(Cell c, Tile t);
    bool occupied(Cell c) const;
    Fighter* find(uint32_t id);
    const Fighter* find(uint32_t id) const;
};
Cell adjacent(Cell c, Direction d);
Cell standing(const Fighter& f);
void spawnAt(Fighter& f, Cell cell);
Direction directionFor(int x, int y);
void move(const Arena& a, Fighter& f, Direction d);
int botCount(int target, int humans);

class Game {
public:
    Arena arena;
    void start(uint32_t round, const std::vector<Member>& members, uint32_t seed, Difficulty difficulty = Difficulty::Normal, GameOptions options = {});
    void step(const std::vector<Input>& inputs);
    void predict(Fighter& fighter, Input input);
    void remove(uint32_t id);

private:
    std::mt19937 rng_;
    int lastPlantTick_{};
    struct Bot {
        std::optional<Cell> waypoint;
        Cell origin{};
        int nextThink{};
    };
    Difficulty difficulty_{Difficulty::Normal};
    std::vector<std::optional<Bot>> bots_;
    bool dropLoot_{true};
    void scatter(const Fighter& f);
    void plant(Fighter& f);
    void resolveExplosions();
    void runBots();
    void act(Fighter& fighter, Input input);
    void collect(Fighter& fighter);
};
}
