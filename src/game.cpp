#include "game.hpp"
#include <algorithm>
#include <array>
#include <queue>
#include <utility>

namespace qb {
namespace {
constexpr std::array<Direction, 4> directions{Up, Left, Down, Right};
constexpr int fuseTicks = 150;
constexpr int flameTicks = 28;
bool open(Tile tile) { return tile != Wall && tile != Crate; }

template<class Visit>
void footprint(const Arena& arena, const Bomb& bomb, Visit visit) {
    if (bomb.gas) {
        for (int dy=-gasRadius; dy<=gasRadius; ++dy)
            for (int dx=-gasRadius; dx<=gasRadius; ++dx) {
                Cell c{bomb.cell.x+dx,bomb.cell.y+dy};
                if (dx*dx+dy*dy<=gasRadius*gasRadius && arena.inside(c) && arena.at(c)!=Wall)
                    visit(c);
            }
        return;
    }
    visit(bomb.cell);
    for (Direction direction : directions) {
        Cell c = bomb.cell;
        for (int step = 0; step < bomb.reach; ++step) {
            c = adjacent(c, direction);
            if (arena.at(c) == Wall) break;
            visit(c);
            if (arena.at(c) == Crate || arena.at(c) >= ExtraBomb || arena.occupied(c)) break;
        }
    }
}

constexpr int center = tileUnits / 2;
constexpr int radius = 235;
constexpr int chargeRadius = 285;


int cellCenter(int index) { return index * tileUnits + center; }
int speedOf(const Fighter& f) { return 61 + 10 * f.speed; }
int offset(const Arena& a, Cell c) { return c.y * a.width + c.x; }

bool overlapsBomb(int x, int y, const Bomb& b) {
    return std::abs(x - cellCenter(b.cell.x)) < radius + chargeRadius &&
           std::abs(y - cellCenter(b.cell.y)) < radius + chargeRadius;
}

bool reserved(const Arena& a, Cell c) {
    return std::ranges::any_of(a.bombs,[&](const Bomb& b) {
        return b.cell==c || b.destination()==c;
    });
}

bool startSegment(const Arena& a, Bomb& b, Direction d, bool glide, bool vault) {
    Cell target=adjacent(b.cell,d);
    if (b.gas) return false;
    bool jump=a.at(target)==Crate || a.at(target)==Wall;
    if (jump ? !vault : !glide) return false;
    if (jump) target=adjacent(target,d);
    if (a.at(target)!=Floor || reserved(a,target)) return false;
    if (std::ranges::any_of(a.fighters,[&](const Fighter& f) {
        return f.alive && std::abs(f.x-cellCenter(target.x))<radius+chargeRadius &&
               std::abs(f.y-cellCenter(target.y))<radius+chargeRadius;
    })) return false;
    b.motion=d;
    b.jumping=jump;
    b.glide=glide;
    b.vault=vault;
    b.phase=0;
    return true;
}

bool push(Arena& a, const Fighter& f, Direction d) {
    if ((!f.kick && !f.vault) || d==Idle || d>Right) return false;
    Cell here=standing(f), ahead=adjacent(here,d);
    int dx=(ahead.x-here.x)*speedOf(f), dy=(ahead.y-here.y)*speedOf(f);
    for (auto& b : a.bombs) {
        if (b.cell!=ahead || b.motion!=Idle || b.fuse<=0) continue;
        if (overlapsBomb(f.x+dx,f.y+dy,b) && !overlapsBomb(f.x,f.y,b))
            return startSegment(a,b,d,f.kick,f.vault);
    }
    return false;
}

void advanceBombs(Arena& a) {
    for (Bomb& b : a.bombs) {
        if (b.motion==Idle || b.fuse<=0) continue;
        // Transfer damage and collision to the landing tile halfway through the arc.
        Cell target=b.destination();
        if (++b.phase==b.duration()/2) {
            b.cell=target;
            if (std::ranges::find(a.flames,target,&Flame::cell)!=a.flames.end()) b.fuse=0;
        }
        if (b.phase==b.duration()) {
            if (!b.glide || !startSegment(a,b,b.motion,b.glide,b.vault)) {
                b.phase=0;
                b.motion=Idle;
                b.jumping=b.glide=b.vault=false;
            }
        }
    }
}

std::optional<Cell> tunnelExit(const Arena& a, Cell entry) {
    Tile tile = a.at(entry);
    if (!isTunnel(tile)) return {};
    auto other = std::ranges::find(a.tiles, tile);
    if (other == a.tiles.begin()+offset(a,entry))
        other = std::find(other+1,a.tiles.end(),tile);
    if (other == a.tiles.end()) return {};
    int i = static_cast<int>(other - a.tiles.begin());
    Cell exit{i % a.width, i / a.width};
    return reserved(a,exit) ? std::nullopt : std::optional{exit};
}

bool legal(const Arena& a, int x, int y, int previousX, int previousY) {
    if (x < radius || y < radius || x >= a.width * tileUnits - radius ||
        y >= a.height * tileUnits - radius) return false;
    for (int row = (y-radius)/tileUnits; row <= (y+radius-1)/tileUnits; ++row)
        for (int col = (x-radius)/tileUnits; col <= (x+radius-1)/tileUnits; ++col)
            if (!open(a.at({col,row}))) return false;
    for (const Bomb& bomb : a.bombs) {
        if (overlapsBomb(x,y,bomb) && !overlapsBomb(previousX,previousY,bomb)) return false;
        if (bomb.motion!=Idle && !bomb.crossed()) {
            Bomb landing=bomb;
            landing.cell=bomb.destination();
            if (overlapsBomb(x,y,landing) && !overlapsBomb(previousX,previousY,landing)) return false;
        }
    }
    return true;
}

void translate(const Arena& a, Fighter& f, int dx, int dy) {
    int oldX = f.x, oldY = f.y;
    Cell previous = standing(f);
    auto axis = [&](int delta, bool horizontal) {
        if (!delta) return;
        int fullX = f.x + (horizontal ? delta : 0);
        int fullY = f.y + (!horizontal ? delta : 0);
        if (legal(a,fullX,fullY,f.x,f.y)) { f.x = fullX; f.y = fullY; return; }
        int sign = delta < 0 ? -1 : 1;
        int low = 0, high = std::abs(delta) - 1;
        while (low < high) {
            int amount = (low + high + 1) / 2;
            int x = f.x + (horizontal ? amount * sign : 0);
            int y = f.y + (!horizontal ? amount * sign : 0);
            if (legal(a,x,y,f.x,f.y)) low = amount;
            else high = amount - 1;
        }
        (horizontal ? f.x : f.y) += low * sign;
    };
    axis(dx,true);
    axis(dy,false);
    // Spend only the unused part of a straight step on clearing a grazing corner.
    if ((dx==0) != (dy==0)) {
        const bool horizontal = dx!=0;
        int remaining = std::abs(dx+dy)-std::abs(f.x-oldX)-std::abs(f.y-oldY);
        if (remaining>0) {
            int across = horizontal ? f.y : f.x;
            int local = across % tileUnits;
            int correction = std::clamp(local,radius,tileUnits-radius)-local;
            if (correction && std::abs(correction)<=tileUnits/6) {
                int clearX = f.x + (horizontal ? 0 : correction);
                int clearY = f.y + (horizontal ? correction : 0);
                if (legal(a,clearX,clearY,f.x,f.y) && legal(a,clearX+dx,clearY+dy,clearX,clearY))
                    axis(std::clamp(correction,-remaining,remaining),!horizontal);
            }
        }
    }
    f.moving = f.x != oldX || f.y != oldY;
    if (!f.moving) return;
    Cell entry = standing(f);
    int ox = f.x - cellCenter(entry.x), oy = f.y - cellCenter(entry.y);
    Tile tile = a.at(entry);
    if (!isTunnel(tile)) {
        f.tunnelLock = false;
        return;
    }
    if (f.tunnelLock && previous == entry) return;
    if (auto exit = tunnelExit(a,entry)) {
        int x = cellCenter(exit->x) + ox, y = cellCenter(exit->y) + oy;
        // Preserve the entry offset unless the exit backs onto a solid wall.
        if (!legal(a,x,y,0,0)) {
            x = cellCenter(exit->x) + std::clamp(ox,radius-center,center-radius);
            y = cellCenter(exit->y) + std::clamp(oy,radius-center,center-radius);
        }
        if (legal(a,x,y,0,0)) {
            f.x = x; f.y = y;
            f.tunnelLock = true;
            return;
        }
    }
    // A plugged tunnel cannot be crossed as an ordinary floor tile.
    if (previous != entry) {
        f.x = oldX;
        f.y = oldY;
        f.moving = false;
    }
}

std::vector<bool> blastWave(Arena& a, std::vector<Flame>* geometry = nullptr) {
    std::vector<size_t> queue;
    std::vector<bool> scheduled(a.bombs.size());
    for (size_t i = 0; i < a.bombs.size(); ++i) {
        if (a.bombs[i].fuse > 0) continue;
        scheduled[i] = true;
        queue.push_back(i);
    }
    if (queue.empty()) return {};
    std::vector<bool> hit(a.tiles.size());
    for (size_t head = 0; head < queue.size(); ++head) {
        Cell origin = a.bombs[queue[head]].cell;
        footprint(a,a.bombs[queue[head]],[&](Cell cell) {
            int index=offset(a,cell);
            if (geometry) {
                auto& flame=(*geometry)[index];
                int dx=cell.x-origin.x, dy=cell.y-origin.y;
                int distance=std::abs(dx)+std::abs(dy);
                // Where blasts overlap, credit the closest bomb (first blast breaks ties).
                if (!hit[index] || distance<flame.distance) {
                    flame.distance=static_cast<uint8_t>(distance);
                    flame.owner=a.bombs[queue[head]].owner;
                }
                if (distance && !a.bombs[queue[head]].gas) {
                    int previous=index-(dx+dy*a.width)/distance;
                    flame.links |= dx>0 ? West : dx<0 ? East : dy>0 ? North : South;
                    (*geometry)[previous].links |= dx>0 ? East : dx<0 ? West : dy>0 ? South : North;
                }
            }
            hit[index] = true;
            for (size_t i = 0; i < a.bombs.size(); ++i) {
                if (scheduled[i] || a.bombs[i].gas || a.bombs[i].cell != cell) continue;
                scheduled[i] = true;
                queue.push_back(i);
            }
        });
    }
    a.exploded += static_cast<uint32_t>(queue.size());
    size_t i = 0;
    std::erase_if(a.bombs,[&](const Bomb&) { return scheduled[i++]; });
    return hit;
}

struct Interval { int from{}, until{}; };
class Danger {
public:
    explicit Danger(const Arena& source, std::optional<Bomb> extra = {}) : width_(source.width), flames_(source.tiles.size()) {
        for (const auto& flame : source.flames) flames_[offset(source,flame.cell)].push_back({0,flame.life});
        if (source.bombs.empty() && !extra) return;
        Arena model;
        model.width = source.width; model.height = source.height;
        model.tiles = source.tiles; model.bombs = source.bombs;
        if (extra) model.bombs.push_back(*extra);
        if (std::ranges::any_of(model.bombs,[](const Bomb& b){ return b.motion!=Idle; })) {
            model.fighters=source.fighters;
            model.flames=source.flames;
        }
        int time = 0;
        while (!model.bombs.empty()) {
            int advance = std::max(0,std::ranges::min(model.bombs,{},&Bomb::fuse).fuse);
            if (advance>0 && std::ranges::any_of(model.bombs,[](const Bomb& b){ return b.motion!=Idle; })) {
                advance=1;
                std::erase_if(model.flames,[](Flame& f){return --f.life<=0;});
                advanceBombs(model);
            }
            time += advance;
            for (Bomb& b : model.bombs) b.fuse -= advance;
            auto hit = blastWave(model);
            for (size_t i = 0; i < hit.size(); ++i) {
                if (!hit[i]) continue;
                flames_[i].push_back({time,time+flameTicks});
                if (model.tiles[i] == Crate || model.tiles[i] >= ExtraBomb) model.tiles[i] = Floor;
            }
        }
    }
    bool safe(Cell c, int from, int until) const {
        return std::ranges::none_of(flames_[c.y * width_ + c.x],
            [&](Interval i) { return i.from <= until && i.until >= from; });
    }
private:
    int width_;
    std::vector<std::vector<Interval>> flames_;
};
}

Cell adjacent(Cell c, Direction d) {
    if (d == Up) --c.y;
    if (d == Down) ++c.y;
    if (d == Left) --c.x;
    if (d == Right) ++c.x;
    return c;
}

Cell Bomb::destination() const {
    if (motion==Idle || crossed()) return cell;
    Cell next=adjacent(cell,motion);
    return jumping ? adjacent(next,motion) : next;
}

bool Arena::inside(Cell c) const { return c.x >= 0 && c.y >= 0 && c.x < width && c.y < height; }
Tile Arena::at(Cell c) const { return inside(c) ? tiles[c.y * width + c.x] : Wall; }
void Arena::put(Cell c, Tile tile) { if (inside(c)) tiles[c.y * width + c.x] = tile; }
bool Arena::occupied(Cell c) const {
    return std::ranges::any_of(bombs, [=](const Bomb& bomb) { return bomb.cell == c; });
}
Fighter* Arena::find(uint32_t id) {
    auto iter = std::ranges::find(fighters, id, &Fighter::id);
    return iter == fighters.end() ? nullptr : &*iter;
}
const Fighter* Arena::find(uint32_t id) const {
    auto iter = std::ranges::find(fighters, id, &Fighter::id);
    return iter == fighters.end() ? nullptr : &*iter;
}

Cell standing(const Fighter& f) { return {f.x / tileUnits, f.y / tileUnits}; }
void spawnAt(Fighter& f, Cell cell) {
    f.x = cellCenter(cell.x);
    f.y = cellCenter(cell.y);
    f.tunnelLock = f.moving = false;
}

Direction directionFor(int x, int y) {
    if (y < 0) return x < 0 ? UpLeft : x > 0 ? UpRight : Up;
    if (y > 0) return x < 0 ? DownLeft : x > 0 ? DownRight : Down;
    return x < 0 ? Left : x > 0 ? Right : Idle;
}

void move(const Arena& a, Fighter& f, Direction d) {
    if (!f.alive) return;
    constexpr std::array<Cell,9> vectors{{{0,0},{0,-1},{0,1},{-1,0},{1,0},{-1,-1},{1,-1},{-1,1},{1,1}}};
    auto [x,y] = vectors[d];
    int step = speedOf(f);
    if (x && y) step = (step * 181 + 128) / 256;
    if (d != Idle) f.facing = x ? directionFor(x,0) : d;
    translate(a,f,x*step,y*step);
}

int botCount(int target, int humans) {
    return std::max(0, std::clamp(target, 0, maxPlayers) - humans);
}

void Game::start(uint32_t round, const std::vector<Member>& members, uint32_t seed, Difficulty difficulty, GameOptions options) {
    dropLoot_ = options.dropLoot;
    difficulty_ = difficulty;
    rng_.seed(seed);
    lastPlantTick_=0;
    auto previous = std::move(arena.fighters);
    arena = {};
    arena.round = round;
    bool small = members.size() <= 8;
    int slots = 3;
    while (slots * slots < static_cast<int>(members.size())) ++slots;
    arena.width = small ? 19 : slots * 4 + 3;
    arena.height = small ? 15 : arena.width;
    arena.tiles.resize(arena.width * arena.height);
    for (int y = 0; y < arena.height; ++y) {
        for (int x = 0; x < arena.width; ++x) {
            Cell c{x, y};
            bool border=x==0 || y==0 || x==arena.width-1 || y==arena.height-1;
            // Open some pillars, keeping the odd rows and columns connected after blasting.
            bool pillar=!(x%2) && !(y%2) && rng_()%100<82;
            if (border || pillar) {
                arena.put(c, Wall);
            } else if (rng_()%100<53) {
                arena.put(c, Crate);
            }
        }
    }

    std::vector<Cell> starts{{1,1}, {17,13}, {17,1}, {1,13}, {9,1}, {9,13}, {1,7}, {17,7}};
    if (!small) {
        starts.clear();
        for (int y = 0; y < slots; ++y)
            for (int x = 0; x < slots; ++x) starts.push_back({3 + 4*x, 3 + 4*y});
        std::shuffle(starts.begin(), starts.end(), rng_);
    }
    for (size_t i = 0; i < members.size(); ++i) {
        Cell start = starts[i];
        arena.put(start, Floor);
        for (Direction direction : directions) {
            Cell c = adjacent(start, direction);
            for (int distance = 0; distance < 2 && arena.at(c) != Wall; ++distance) {
                arena.put(c, Floor);
                c = adjacent(c, direction);
            }
        }
        // Clear a turn beyond the first two steps, even at a corner spawn.
        int inwardX=start.x<arena.width/2 ? 1 : -1;
        int inwardY=start.y<arena.height/2 ? 1 : -1;
        arena.put({start.x+2*inwardX,start.y+inwardY},Floor);
        for (int y : {-1, 1})
            for (int x : {-1, 1})
                if (arena.at({start.x + x, start.y + y}) != Wall)
                    arena.put({start.x + x, start.y + y}, Floor);
        Fighter fighter;
        fighter.id = members[i].id;
        auto prior = std::ranges::find(previous, fighter.id, &Fighter::id);
        if (round > 1 && prior != previous.end()) fighter.score = prior->score;
        fighter.avatar = members[i].avatar;
        spawnAt(fighter,start);
        arena.fighters.push_back(fighter);
    }
    // Place portals at well-separated intersections outside the spawn lanes.
    std::vector<Cell> sites;
    int first=small ? 3 : 1;
    for (int y=first;y<arena.height-1;y+=4)
        for (int x=small ? 3 : 5;x<arena.width-1;x+=4) {
            if (std::ranges::none_of(arena.fighters,[&](const Fighter& f) {
                Cell start=standing(f);
                return std::abs(start.x-x)+std::abs(start.y-y)<4;
            })) sites.push_back({x,y});
        }
    std::shuffle(sites.begin(),sites.end(),rng_);
    int pairs=(static_cast<int>(members.size())*std::clamp(options.tunnelPercent,0,25)+99)/100;
    for (int pair=0;pair<pairs && sites.size()>=2;++pair) {
        Cell entry=sites.back();
        sites.pop_back();
        auto far=std::ranges::max_element(sites,{},[&](Cell c) {
            return std::abs(c.x-entry.x)+std::abs(c.y-entry.y);
        });
        Cell exit=*far;
        sites.erase(far);
        for (Cell c : {entry,exit}) {
            arena.put(c,static_cast<Tile>(TunnelA+pair));
            for (Direction d : directions)
                if (arena.at(adjacent(c,d))!=Wall) arena.put(adjacent(c,d),Floor);
        }
    }
    // Keep the unique pickup out of starting lanes and portal approaches.
    std::vector<Cell> pickups;
    for (int y=1;y<arena.height-1;++y)
        for (int x=1;x<arena.width-1;++x) {
            Cell c{x,y};
            if (arena.at(c)!=Floor || std::ranges::any_of(directions,[&](Direction d) {
                return isTunnel(arena.at(adjacent(c,d)));
            })) continue;
            if (std::ranges::none_of(arena.fighters,[&](const Fighter& f) {
                Cell s=standing(f);
                return std::abs(s.x-x)+std::abs(s.y-y)<=2;
            })) pickups.push_back(c);
        }
    if (pickups.empty()) {
        for (int y=1;y<arena.height-1;++y)
            for (int x=1;x<arena.width-1;++x)
                if (arena.at({x,y})==Crate) pickups.push_back({x,y});
    }
    if (!pickups.empty()) arena.put(pickups[rng_()%pickups.size()],Gas);
    bots_.clear();
    for (size_t i = 0; i < members.size(); ++i) {
        if (members[i].bot) {
            Bot bot;
            bot.nextThink = static_cast<int>(i % 5);
            bots_.push_back(bot);
        } else {
            bots_.push_back(std::nullopt);
        }
    }
}

namespace {
Bomb makeBomb(const Fighter& f, Cell cell) {
    Bomb b{f.id,cell,f.gas ? gasTicks : fuseTicks*(f.remote ? 2 : 1),f.gas ? gasRadius : f.range};
    b.gas=f.gas;
    b.longFuse=f.remote || f.gas;
    return b;
}

auto oldestRegular(Arena& a, uint32_t owner) {
    return std::ranges::find_if(a.bombs,[&](const Bomb& b){ return b.owner==owner && !b.gas; });
}
}

void Game::plant(Fighter& f) {
    Cell cell = standing(f);
    if (reserved(arena,cell)) return;
    auto count = std::ranges::count(arena.bombs, f.id, &Bomb::owner);
    if (count >= f.capacity) return;
    arena.bombs.push_back(makeBomb(f,cell));
    f.gas=false;
    ++arena.planted;
    lastPlantTick_=arena.tick;
}

void Game::resolveExplosions() {
    for (Bomb& bomb : arena.bombs) --bomb.fuse;
    if (std::ranges::none_of(arena.bombs,[](const Bomb& bomb){return bomb.fuse<=0;})) return;
    std::vector<Flame> geometry(arena.tiles.size());
    auto hit = blastWave(arena,&geometry);
    for (size_t i = 0; i < hit.size(); ++i) {
        if (!hit[i]) continue;
        Cell c{static_cast<int>(i) % arena.width, static_cast<int>(i) / arena.width};
        auto flame = std::ranges::find(arena.flames, c, &Flame::cell);
        Flame next{c,flameTicks,geometry[i].links,geometry[i].distance,geometry[i].owner};
        if (flame == arena.flames.end()) arena.flames.push_back(next);
        else *flame = next;
        Tile tile = arena.tiles[i];
        if (tile == Crate) {
            arena.tiles[i] = rng_() % 100 < 38 ? static_cast<Tile>(ExtraBomb + rng_() % (Vault-ExtraBomb+1)) : Floor;
        } else if (tile >= ExtraBomb && tile != Gas) {
            arena.tiles[i] = Floor;
        }
    }
}

namespace {
struct Route {
    Cell target{};
    bool wait{true}, safe{};
};

// After a quiet spell, walk to a reachable firing position instead of chasing
// another moving bot around a pillar. Only used after all hazards have expired.
Route seekTarget(const Arena& a, const Fighter& f, Cell opponent) {
    Cell start=standing(f);
    std::queue<std::pair<Cell,Cell>> queue;
    std::vector<bool> visited(a.tiles.size());
    queue.emplace(start,start);
    visited[offset(a,start)]=true;
    std::optional<Cell> crateRoute;
    while (!queue.empty()) {
        auto [cell,first]=queue.front();
        queue.pop();
        if (cell!=start) {
            bool attack=false;
            footprint(a,makeBomb(f,cell),[&](Cell c) {
                if (c==opponent) attack=true;
                if (!crateRoute && a.at(c)==Crate) crateRoute=first;
            });
            if (attack) return {first,false,true};
        }
        for (Direction d : directions) {
            Cell step=adjacent(cell,d);
            if (!open(a.at(step))) continue;
            Cell to=tunnelExit(a,step).value_or(step);
            if (visited[offset(a,to)]) continue;
            visited[offset(a,to)]=true;
            queue.emplace(to,cell==start ? step : first);
        }
    }
    return crateRoute ? Route{*crateRoute,false,true} : Route{};
}

Route route(const Arena& a, const Fighter& f, const Danger& danger, Difficulty difficulty, bool escape,
            Cell previous, std::optional<Cell> newlyPlanted = {}) {
    struct Node { Cell cell, first; int time, length; };
    Cell start = standing(f);
    const int travel = (tileUnits + speedOf(f) - 1) / speedOf(f);
    constexpr int horizon = gasTicks + flameTicks + 3;
    constexpr int wait = 8;
    const int budget = difficulty == Difficulty::Easy ? 85 : difficulty == Difficulty::Normal ? 155 : 225;
    Route best{start,true,false};
    int bestScore = -10000;
    std::queue<Node> queue;
    queue.push({start,start,0,0});
    // Time buckets allow waiting for flames to extinguish without repeatedly visiting identical states.
    std::vector<uint64_t> seen(a.tiles.size());
    seen[offset(a,start)] = 1;
    const Fighter* nearest = nullptr;
    auto distance = [](Cell x, Cell y) { return std::abs(x.x-y.x)+std::abs(x.y-y.y); };
    for (const Fighter& other : a.fighters)
        if (other.alive && other.id != f.id &&
            (!nearest || distance(start,standing(other)) < distance(start,standing(*nearest)))) nearest = &other;

    for (int work = 0; work < budget && !queue.empty(); ++work) {
        auto [cell,first,time,length] = queue.front();
        queue.pop();
        bool refuge = danger.safe(cell,time,horizon);
        if (escape && refuge) return {first,first==start,true};
        if (!escape && refuge && length>0) {
            int score = -length * 5 - (first == previous ? 8 : 0);
            if (a.at(cell) >= ExtraBomb) score += difficulty == Difficulty::Easy ? 32 : 48;
            int crates = 0;
            for (Direction d : directions) crates += a.at(adjacent(cell,d)) == Crate;
            score += std::min(crates,2) * (difficulty == Difficulty::Easy ? 14 : 9);
            if (nearest) {
                Cell opponent = standing(*nearest);
                int reach = distance(cell,opponent);
                score += std::min(16,distance(start,opponent)-reach) * (difficulty == Difficulty::Hard ? 9 : difficulty == Difficulty::Normal ? 6 : 4);
                if (difficulty == Difficulty::Hard && (cell.x == opponent.x || cell.y == opponent.y) &&
                    reach > 0 && reach <= f.range) score += 12;
            }
            if (score > bestScore) { bestScore = score; best = {first,first==start,true}; }
        }
        if (time + travel > horizon || length >= (escape ? 10 : 9)) continue;
        auto enqueue = [&](Cell destination, Cell waypoint, int arrival, int distance) {
            uint64_t bit = escape ? 1ULL << (arrival / wait) : 1u;
            auto& visits = seen[offset(a,destination)];
            if (visits & bit) return;
            visits |= bit;
            queue.push({destination,time ? first : waypoint,arrival,distance});
        };
        for (Direction d : directions) {
            Cell step = adjacent(cell,d);
            if (!open(a.at(step)) || reserved(a,step) || step == newlyPlanted) continue;
            bool hole = isTunnel(a.at(step));
            auto exit = tunnelExit(a,step);
            if (hole && !exit) continue;
            Cell destination = exit.value_or(step);
            int half = travel / 2;
            int teleport = hole && destination != step ? half : travel;
            if (!danger.safe(cell,time,time+half) || !danger.safe(step,time+half,time+teleport) ||
                !danger.safe(destination,time+teleport,time+travel)) continue;
            enqueue(destination,step,time+travel,length+1);
        }
        // Waiting is useful for escaping fire, but must never win a pursuit
        // just because standing still avoids the penalty for turning around.
        if (escape && danger.safe(cell,time,time+wait)) enqueue(cell,cell,time+wait,length+1);
    }
    return best;
}
}

void Game::runBots() {
    if (std::ranges::none_of(bots_,[](const auto& bot){return bot.has_value();})) return;
    std::optional<Danger> danger;
    for (size_t i = 0; i < bots_.size(); ++i) {
        if (!bots_[i] || !arena.fighters[i].alive) continue;
        Bot& bot = *bots_[i];
        Fighter& f = arena.fighters[i];
        if (bot.waypoint && f.tunnelLock && standing(f) != *bot.waypoint && standing(f) != bot.origin)
            bot.waypoint = standing(f);
        if (bot.waypoint && f.x == cellCenter(bot.waypoint->x) && f.y == cellCenter(bot.waypoint->y)) {
            bot.waypoint.reset();
            int reaction = difficulty_ == Difficulty::Easy ? 5 : difficulty_ == Difficulty::Normal ? 2 : 0;
            if (reaction) {
                if (!danger) danger.emplace(arena);
                if (danger->safe(standing(f),0,fuseTicks))
                    bot.nextThink = arena.tick + reaction;
            }
        }
        if (!bot.waypoint && arena.tick >= bot.nextThink) {
            if (!danger) danger.emplace(arena);
            Cell here = standing(f);
            if (f.x != cellCenter(here.x) || f.y != cellCenter(here.y)) {
                bot.waypoint = here;
            } else {
                bool threatened = !danger->safe(here,0,gasTicks+flameTicks);
                Route next;
                if (arena.tick-lastPlantTick_>5*tickRate && arena.bombs.empty() && arena.flames.empty()) {
                    for (size_t j=0;j<bots_.size();++j) {
                        if (bots_[j] || !arena.fighters[j].alive) continue;
                        next=seekTarget(arena,f,standing(arena.fighters[j]));
                        break;
                    }
                }
                if (!next.safe) next=route(arena,f,*danger,difficulty_,threatened,bot.origin);
                Bomb hypothetical=makeBomb(f,here);
                bool crate = false, rival = false;
                footprint(arena,hypothetical,[&](Cell c){
                    crate |= arena.at(c) == Crate;
                    for (const Fighter& other : arena.fighters)
                        rival |= other.alive && other.id != f.id && standing(other) == c;
                });
                if (!threatened && (crate || rival) &&
                    !reserved(arena,here) && std::ranges::count(arena.bombs,f.id,&Bomb::owner) < f.capacity) {
                    Danger withBomb(arena,hypothetical);
                    auto escape = route(arena,f,withBomb,difficulty_,true,bot.origin,here);
                    if (escape.safe && !escape.wait) {
                        plant(f);
                        danger = std::move(withBomb);
                        next = escape;
                    }
                }
                if (difficulty_ == Difficulty::Hard && f.remote && !threatened) {
                    auto oldest = oldestRegular(arena,f.id);
                    if (oldest != arena.bombs.end() && oldest->fuse < 2*fuseTicks) {
                        Arena preview = arena;
                        preview.bombs[oldest-arena.bombs.begin()].fuse = 0;
                        Danger early(preview);
                        bool opponentHit = std::ranges::any_of(arena.fighters,[&](const Fighter& other) {
                            return other.alive && other.id != f.id && !early.safe(standing(other),0,1);
                        });
                        if (opponentHit && early.safe(here,0,flameTicks)) {
                            oldest->fuse = 0;
                            danger = std::move(early);
                        }
                    }
                }
                // A trapped bot can make its current tile safe by pushing a nearby bomb away.
                if (threatened && !next.safe && (f.kick || f.vault)) {
                    for (Direction d : directions) {
                        Cell target=adjacent(here,d);
                        if (!arena.occupied(target)) continue;
                        Arena preview=arena;
                        auto b=std::ranges::find(preview.bombs,target,&Bomb::cell);
                        if (b->motion!=Idle || b->fuse<=center/speedOf(f)+5 ||
                            !startSegment(preview,*b,d,f.kick,f.vault)) continue;
                        if (Danger(preview).safe(here,0,gasTicks+flameTicks)) {
                            next={target,false,true};
                            break;
                        }
                    }
                }
                if (!next.wait) {
                    bot.waypoint = next.target;
                    bot.origin = here;
                } else {
                    int pause = difficulty_ == Difficulty::Easy ? 13 : difficulty_ == Difficulty::Normal ? 7 : 4;
                    bot.nextThink = arena.tick + (threatened ? 2 : pause);
                }
            }
        }
        f.moving = false;
        if (bot.waypoint) {
            int dx = cellCenter(bot.waypoint->x)-f.x, dy = cellCenter(bot.waypoint->y)-f.y;
            // Keep each leg axis-aligned so the hazard search and travel use the same path.
            if (dx) dy = 0;
            f.facing = directionFor(dx,dy);
            int speed = speedOf(f);
            if (push(arena,f,f.facing)) {
                danger.reset();
                bot.waypoint=standing(f);
                continue;
            }
            translate(arena,f,std::clamp(dx,-speed,speed),std::clamp(dy,-speed,speed));
            if (!f.moving) { bot.waypoint.reset(); bot.nextThink = arena.tick+1; }
        }
        collect(f);
    }
}

void Game::collect(Fighter& f) {
    Cell cell = standing(f);
    Tile item = arena.at(cell);
    if (item < ExtraBomb || std::ranges::find(arena.flames,cell,&Flame::cell) != arena.flames.end()) return;
    f.upgraded = false;
    if (item == ExtraBomb && f.capacity < 5) { ++f.capacity; f.upgraded = true; }
    if (item == Speed && f.speed < 4) { ++f.speed; f.upgraded = true; }
    if (item == Range && f.range < 7) { ++f.range; f.upgraded = true; }
    if (item == Remote && !f.remote) { f.remote = f.upgraded = true; }
    if (item == Kick && !f.kick) f.kick = f.upgraded = true;
    if (item == Vault && !f.vault) f.vault = f.upgraded = true;
    if (item == Gas) f.gas = f.upgraded = true;
    f.pickup = item;
    ++f.pickupSerial;
    arena.put(cell,Floor);
}

void Game::act(Fighter& f, Input input) {
    f.inputSequence = input.sequence;
    if (input.remote && f.remote) {
        auto bomb = oldestRegular(arena,f.id);
        if (bomb != arena.bombs.end()) bomb->fuse = 0;
    }
    if (input.bomb) plant(f);
    push(arena,f,input.direction);
    move(arena,f,input.direction);
    collect(f);
}

// Only used on the client's private arena copy. No damage, scoring or RNG.
void Game::predict(Fighter& f, Input input) {
    act(f,input);
    advanceBombs(arena);
    for (auto& b : arena.bombs) b.fuse=std::max(0,b.fuse-1);
}

void Game::scatter(const Fighter& f) {
    std::vector<Tile> items;
    if (f.gas) items.push_back(Gas);
    items.insert(items.end(),f.capacity-1,ExtraBomb);
    items.insert(items.end(),f.speed,Speed);
    items.insert(items.end(),f.range-2,Range);
    if (f.remote) items.push_back(Remote);
    if (f.kick) items.push_back(Kick);
    if (f.vault) items.push_back(Vault);
    if (items.empty()) return;
    std::vector<Cell> free;
    for (int y=0;y<arena.height;++y)
        for (int x=0;x<arena.width;++x) {
            Cell c{x,y};
            if (arena.at(c)==Floor && !reserved(arena,c) &&
                std::ranges::find(arena.flames,c,&Flame::cell)==arena.flames.end() &&
                std::ranges::none_of(arena.fighters,[&](const Fighter& other){
                    return other.alive && standing(other)==c;
                })) free.push_back(c);
        }
    Cell origin=standing(f);
    std::shuffle(free.begin(),free.end(),rng_);
    std::stable_sort(free.begin(),free.end(),[&](Cell a,Cell b){
        auto ring=[&](Cell c){return std::max(std::abs(c.x-origin.x),std::abs(c.y-origin.y))/3;};
        return ring(a)<ring(b);
    });
    for (size_t i=0;i<std::min(items.size(),free.size());++i) arena.put(free[i],items[i]);
}

void Game::step(const std::vector<Input>& inputs) {
    if (arena.finished) return;
    ++arena.tick;
    for (size_t i = 0; i < arena.fighters.size(); ++i)
        if (arena.fighters[i].alive && !bots_[i])
            act(arena.fighters[i],i < inputs.size() ? inputs[i] : Input{});
    runBots();
    std::erase_if(arena.flames, [](Flame& flame) { return --flame.life <= 0; });
    advanceBombs(arena);
    resolveExplosions();
    int living = 0;
    uint32_t last = 0;
    bool humanAlive = false;
    for (size_t i = 0; i < arena.fighters.size(); ++i) {
        Fighter& f = arena.fighters[i];
        if (!f.alive) continue;
        auto hit = std::ranges::find(arena.flames, standing(f), &Flame::cell);
        if (hit != arena.flames.end()) {
            f.alive = false;
            if (dropLoot_) scatter(f);
            f.gas=false;
            if (hit->owner == f.id) ++f.score.suicides;
            else if (auto* killer = arena.find(hit->owner)) ++killer->score.kills;
        }
        if (f.alive) { ++living; last = f.id; humanAlive |= !bots_[i]; }
    }
    if (!humanAlive || living <= 1 || arena.tick >= roundTicks) {
        arena.finished = true;
        arena.winner = living == 1 ? last : 0;
        if (auto* winner = arena.find(arena.winner)) ++winner->score.wins;
    }
}

void Game::remove(uint32_t id) {
    if (auto* f = arena.find(id)) f->alive = false;
}
}
