#include "session.hpp"
#include "prediction.hpp"
#include "navigation.hpp"
#include "socket.hpp"
#include "wire.hpp"

#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <string_view>
#include <iostream>

namespace {
void require(bool condition, const char* message) {
    if (condition) return;
    std::cerr << message << '\n';
    std::exit(1);
}

void delayedInputs() {
    using namespace qb;
    Game host;
    host.start(1,{{1,"Host"},{2,"Client"}},73);
    auto& a=host.arena;
    std::ranges::fill(a.tiles,Floor);
    spawnAt(*a.find(2),{3,5});
    Prediction client;
    LocalMotion motion;
    InputQueue queue;
    client.accept(a,2,motion);
    const int origin=client.fighter()->x;
    std::deque<Arena> updates;
    // 200 ms each way, input batches and uneven delivery of server snapshots.
    for (int tick=1;tick<=140;++tick) {
        auto command=[](int seq) {
            return Input{seq<=90 ? Right : Idle,seq==35,false,uint32_t(seq)};
        };
        if (tick>12 && tick%4==0)
            for (int seq=tick-15;seq<=tick-12;++seq) queue.receive(command(seq));
        host.step({{},queue.next()});
        if (tick%3==0) updates.push_back(a);
        if (tick%5==0) {
            while (!updates.empty() && updates.front().tick<=tick-12) {
                client.accept(updates.front(),2,motion);
                updates.pop_front();
            }
        }
        motion.update(1./tickRate);
        client.step(command(tick),motion);
        const auto& f=*client.fighter();
        require(f.x==origin+std::min(tick,90)*61,"Delayed input was applied twice or lost");
        if (tick<=90) {
            int middle=motion.render(f,.5).x;
            require(middle==f.x-30 || middle==f.x-31,"Uneven sub-tick movement");
        }
        if (tick==35) require(client.pendingBombs().size()==1 && a.bombs.empty(),
                             "Local placement waited for the server");
    }
    require(a.planted==1 && a.bombs.front().cell==Cell{5,5} && client.pendingBombs().empty(),
            "Placement lost, duplicated or acknowledged on the wrong cell");
    require(a.find(2)->x==client.fighter()->x,"Movement failed to settle after delayed stop");
    auto& player=*a.find(2);
    int before=player.x;
    player.x-=300;
    client.accept(a,2,motion);
    require(motion.render(*client.fighter(),1).x==before,"Ordinary correction snapped");
    for (int i=0;i<35;++i) motion.update(1./tickRate);
    require(motion.render(*client.fighter(),1).x==player.x,"Correction failed to converge");
    player.alive=false;
    client.accept(a,2,motion);
    client.step({Right,true,false,141},motion);
    require(!client.fighter()->alive && client.pendingBombs().empty(),"Predicted past a server death");

    RemoteMotion others;
    a.tick=0;
    others.accept(a);
    auto startX=a.fighters.front().x;
    a.tick=3;
    a.fighters.front().x+=180;
    others.accept(a);
    others.update(5.5/tickRate);
    auto visible=a.fighters;
    others.apply(visible,2);
    require(visible.front().x==startX+90 && visible.back().x==player.x,
            "Remote interpolation changed local state or followed packet timing");

    InputQueue actions;
    actions.receive({Right,true,false,1});
    actions.receive({Right,true,false,1});
    actions.receive({Up,false,true,2});
    actions.receive({Idle,false,false,3});
    auto first=actions.next(), second=actions.next(), stop=actions.next();
    require(first.bomb && !first.remote && first.direction==Right && second.remote && !second.bomb &&
            second.direction==Up && stop.direction==Idle && stop.sequence==3,"Input burst reordered");
    for (unsigned seq=4;seq<=50;++seq) actions.receive({Left,seq==5,false,seq});
    require(actions.next().bomb,"Stale movement displaced an action");
    for (int i=0;i<5;++i) actions.next();
    require(actions.next().direction==Idle,"A stalled connection kept walking indefinitely");
}

void menuNavigation() {
    using namespace qb;
    const Control back{80,100,100,40}, left{110,200,70,42,false,1},
        right{210,200,70,42,false,1}, address{560,210,210,42,true,2},
        wide{160,265,190,42,false,1}, connect{560,290,210,42,false,2},
        lowerLeft{110,330,70,42,false,1}, lowerRight{210,330,70,42,false,1};
    const std::vector<Control> nodes{back,left,right,address,wide,connect,lowerLeft,lowerRight};
    int col=right.x;
    require(navigateMenu(nodes,right,Nav::Down,col)==wide &&
            navigateMenu(nodes,wide,Nav::Down,col)==lowerRight,"Navigation lost the preferred column");
    require(navigateMenu(nodes,lowerRight,Nav::Down,col)==lowerRight,"Arrow navigation wrapped");
    require(navigateMenu(nodes,right,Nav::Left,col)==left &&
            navigateMenu(nodes,left,Nav::Left,col)==left,"Left arrow moved out of the row");
    require(navigateMenu(nodes,right,Nav::Right,col)==address &&
            navigateMenu(nodes,address,Nav::Down,col)==connect,"Navigation crossed the wrong panel");
    Control c=back;
    for (size_t i=0;i<nodes.size();++i) {
        auto next=navigateMenu(nodes,c,Nav::Next,col);
        require(next==nodes[(i+1)%nodes.size()] && navigateMenu(nodes,next,Nav::Previous,col)==c,
                "Tab and Shift+Tab did not follow opposite reading orders");
        c=next;
    }
}

void randomMaps() {
    for (int n : {2,4,8,9,16,25,36,49,64}) {
        std::vector<qb::Member> party;
        for (int i=0;i<n;++i) party.push_back({uint32_t(i+1),"Pilot"});
        qb::Game game;
        for (unsigned seed=0;seed<64;++seed) {
            auto previous=game.arena.tiles;
            game.start(1,party,seed);
            const auto& a=game.arena;
            require(std::ranges::count(a.tiles,qb::Gas)==1,"Missing or duplicate gas pickup");
            require(a.tiles!=previous,"Seed did not change arena");
            for (const auto& f : a.fighters) {
                auto start=qb::standing(f);
                require(a.at(start)==qb::Floor,"Spawn blocked");
                int exits=0;
                for (auto d : {qb::Left,qb::Right,qb::Up,qb::Down}) {
                    auto neighbor=qb::adjacent(start,d);
                    if (a.at(neighbor)==qb::Floor && a.at(qb::adjacent(neighbor,d))==qb::Floor) ++exits;
                }
                require(exits>=2,"Spawn without escape lanes");
            }
            for (int t=qb::TunnelA;t<=qb::TunnelP;++t) {
                auto count=std::ranges::count(a.tiles,t);
                require(count==(t-qb::TunnelA<(n+3)/4 ? 2 : 0),"Unpaired wormhole");
            }
            for (int i=0;i<a.width*a.height;++i) {
                if (!qb::isTunnel(a.tiles[i])) continue;
                qb::Cell portal{i%a.width,i/a.width};
                auto f=a.fighters.front();
                qb::spawnAt(f,portal);
                f.x-=540;
                qb::move(a,f,qb::Right);
                require(f.tunnelLock && qb::standing(f)!=portal && a.at(qb::standing(f))==a.tiles[i],
                        "Portal did not lead to matching letter");
            }
        }
    }
}

void bombMovement() {
    qb::Game game;
    auto& a=game.arena;
    auto setup=[&](qb::Tile item) {
        game.start(1,{{1,"Kicker"},{2,"Owner"}},19);
        a.tick=0;
        for (int x=1;x<8;++x) a.put({x,1},qb::Floor);
        a.put({8,1},qb::Wall);
        a.put({1,1},item);
        a.bombs={{2,{2,1},140,2}};
        game.step({});
    };
    auto walk=[&] { for (int i=0;i<10;++i) game.step({{qb::Right}}); };
    auto wait=[&](int n) { while (n-->0) game.step({}); };
    setup(qb::Floor);
    walk();
    require(a.bombs.front().motion==qb::Idle,"Pushed without an item");
    setup(qb::Kick);
    walk();
    require(a.find(1)->kick && a.bombs.front().motion==qb::Right,"Kick did not start on contact");
    wait(45);
    require(a.bombs.front().cell==qb::Cell{7,1} && a.bombs.front().motion==qb::Idle &&
            a.bombs.front().owner==2 && a.bombs.front().fuse==84,"Glide changed fuse, owner or wall stop");
    setup(qb::Kick);
    a.put({3,1},qb::Crate);
    walk();
    require(a.bombs.front().motion==qb::Idle,"Kick alone crossed a crate");
    setup(qb::Vault);
    a.put({3,1},qb::Crate);
    walk();
    require(a.bombs.front().jumping,"Vault did not start");
    wait(18);
    require(a.bombs.front().cell==qb::Cell{4,1} && a.bombs.front().motion==qb::Idle &&
            a.at({3,1})==qb::Crate,"Vault missed landing or destroyed crate");
    setup(qb::Vault);
    a.put({3,1},qb::Wall);
    walk();
    wait(16);
    require(a.bombs.front().cell==qb::Cell{4,1} && a.at({3,1})==qb::Wall,"Wall jump failed");
    for (auto block : {qb::Wall,qb::Crate,qb::Range,qb::TunnelA}) {
        setup(qb::Vault);
        a.put({3,1},qb::Crate);
        a.put({4,1},block);
        walk();
        require(a.bombs.front().motion==qb::Idle,"Vault landed on an obstacle");
    }
    setup(qb::Vault);
    a.put({3,1},qb::Crate);
    qb::spawnAt(*a.find(2),{4,1});
    walk();
    require(a.bombs.front().motion==qb::Idle,"Vault landed on another player");
    setup(qb::Kick);
    a.put({1,1},qb::Vault);
    a.put({3,1},qb::Crate);
    a.put({5,1},qb::Kick);
    a.put({6,1},qb::Vault);
    walk();
    wait(7);
    qb::wire::Writer packed;
    qb::wire::snapshot(packed,a);
    qb::wire::Reader packet{packed.data};
    auto copy=qb::wire::snapshot(packet);
    require(packet.done() && copy.find(1)->kick && copy.find(1)->vault && copy.tiles==a.tiles &&
            copy.bombs.front().jumping && copy.bombs.front().phase==a.bombs.front().phase &&
            copy.bombs.front().glide && copy.bombs.front().motion==qb::Right,"LAN lost jump state");
    a.put({5,1},qb::Floor);
    wait(18);
    require(a.bombs.front().cell==qb::Cell{5,1} && a.bombs.front().motion==qb::Idle,
            "Combined kick and vault did not glide up to the item");
    setup(qb::Kick);
    a.bombs.push_back({1,{5,1},110,2});
    walk();
    wait(24);
    require(a.bombs.front().cell==qb::Cell{4,1} && a.bombs.front().motion==qb::Idle,
            "Gliding bomb passed through another bomb");
    setup(qb::Kick);
    a.flames.push_back({{3,1},25});
    walk();
    wait(4);
    require(a.bombs.empty() && a.exploded==1,"Sliding bomb ignored active flames");
    game.start(1,{{1,"Human"},{2,"Bot",0,true,true}},42);
    a.tick=0;
    qb::spawnAt(*a.find(1),{17,13});
    qb::spawnAt(*a.find(2),{1,1});
    a.find(2)->kick=true;
    a.put({1,2},qb::Wall);
    for (int x=1;x<7;++x) a.put({x,1},qb::Floor);
    a.bombs={{1,{2,1},60,2}};
    wait(18);
    require(a.bombs.front().cell.x>2,"Trapped bot failed to kick away bomb");
    setup(qb::Kick);
    walk();
    wait(4);
    a.find(2)->remote=true;
    game.step({{},{qb::Idle,false,true}});
    require(a.bombs.empty() && std::ranges::find(a.flames,qb::Cell{3,1},&qb::Flame::cell)!=a.flames.end(),
            "Owner could not detonate sliding bomb");
}

void scoring() {
    qb::Game game;
    std::vector<qb::Member> players{{1,"One"},{2,"Two"},{3,"Three"}};
    game.start(1,players,42);
    auto& a=game.arena;
    a.tick=0;
    a.bombs={{1,{1,1},1,2},{2,{3,1},100,2}};
    a.put({4,1},qb::Floor);
    qb::spawnAt(*a.find(3),{4,1});
    game.step({});
    require(a.find(1)->score.suicides==1 && !a.find(1)->score.kills &&
            a.find(2)->score.kills==1 && a.find(2)->score.wins==1,
            "Chain reaction credited the wrong bomb or counted suicide as kill");
    std::swap(players[0],players[1]);
    game.start(2,players,42);
    require(a.find(2)->score.wins==1 && a.find(1)->score.suicides==1,
            "Rematch lost scores after roster reorder");
    a.tick=0;
    a.bombs={{2,{2,1},1,1}};
    qb::spawnAt(*a.find(2),{1,3});
    game.step({});
    qb::spawnAt(*a.find(3),{2,1});
    game.step({});
    game.step({});
    require(a.find(2)->score.kills==2,"Lingering fire must count exactly once");
    game.remove(1);
    game.step({});
    require(a.find(2)->score.kills==2 && a.find(2)->score.wins==2,"Disconnect counted as kill");
    qb::wire::Writer packed;
    qb::wire::snapshot(packed,a);
    qb::wire::Reader packet{packed.data};
    auto copy=qb::wire::snapshot(packet);
    require(copy.find(2)->score.kills==2 && copy.find(2)->score.wins==2 &&
            copy.find(1)->score.suicides==1,"Scores lost over LAN");
}

void gameOptions() {
    using namespace qb;
    Game g;
    auto& a=g.arena;
    for (bool drop : {false,true}) {
        g.start(1,{{1,"A"},{2,"B"},{3,"C"}},42,Difficulty::Normal,{drop,0});
        require(std::ranges::none_of(a.tiles,isTunnel),"Zero tunnels ignored");
        std::ranges::fill(a.tiles,Floor);
        auto& f=a.fighters.front();
        f.speed=2; f.range=3; f.capacity=2; f.remote=f.kick=f.vault=f.gas=true;
        a.flames.push_back({{1,1},10});
        g.step({});
        require(std::ranges::count_if(a.tiles,[](Tile t){return t>=ExtraBomb;})==(drop?8:0),
                "Death loot did not reflect inventory or option");
        if (drop) {
            auto i=std::ranges::find(a.tiles,Gas)-a.tiles.begin();
            require(i<int(a.tiles.size()),"Unused gas lost");
            spawnAt(a.fighters[1],{int(i)%a.width,int(i)/a.width});
            g.step({});
            require(a.fighters[1].gas,"Loot not collectible");
        }
    }
    g.start(1,{{1,"A"},{2,"B"},{3,"C"}},42);
    std::ranges::fill(a.tiles,Floor);
    auto& f=a.fighters.front();
    spawnAt(f,{7,7});
    a.put({7,7},Gas);
    f.remote=true;
    g.step({});
    g.step({{Idle,true}});
    require(!f.gas && a.bombs.front().gas && a.bombs.front().fuse==299,"Gas not consumed");
    wire::Writer w;
    wire::snapshot(w,a);
    wire::Reader r{w.data};
    auto copy=wire::snapshot(r);
    require(copy.bombs.front().gas && copy.bombs.front().fuse==299,"Gas snapshot truncated");
    spawnAt(f,{1,1});
    a.put({8,7},Wall); a.put({9,7},Crate);
    spawnAt(a.fighters[1],{10,7});
    spawnAt(a.fighters[2],{10,8});
    a.bombs.push_back({2,{7,6},1,1});
    for (int i=0;i<298;++i) g.step({{Idle,false,true}});
    require(a.exploded==1 && a.bombs.front().fuse==1,"Gas triggered early");
    g.step({});
    require(a.exploded==2 && !a.fighters[1].alive && a.fighters[2].alive &&
            a.at({8,7})==Wall && a.at({9,7})!=Crate,"Gas radius or penetration failed");
    g.step({{Idle,true}});
    require(!a.bombs.front().gas && a.bombs.front().fuse==299,"Remote fuse or single use failed");
}

void mechanics() {
    qb::Game game;
    const std::vector<qb::Member> players{{1,"One",0,true},{2,"Two",1,true}};
    game.start(1,players,42);
    auto& a=game.arena;
    require(a.width==19 && a.fighters.size()==2,"Small arena did not initialize");
    a.tick=0;
    a.put({1,1},qb::Remote);
    game.step({});
    require(a.fighters.front().remote,"Remote pickup was not collected");
    game.step({{qb::Idle,true}});
    require(a.bombs.size()==1,"Bomb was not placed");
    game.step({{qb::Down,false}});
    for(int tick=0;tick<17;++tick) game.step({{qb::Down,false}});
    for(int tick=0;tick<17;++tick) game.step({{qb::Right,false}});
    game.step({{qb::Idle,false,true}});
    require(a.bombs.empty() && a.exploded==1 && !a.flames.empty(),"Remote charge did not detonate");
    qb::wire::Writer packed;
    qb::wire::snapshot(packed,a);
    qb::wire::Reader packet{packed.data};
    auto reconstructed=qb::wire::snapshot(packet);
    require(packet.done() && reconstructed.tiles==a.tiles &&
            reconstructed.exploded==a.exploded && reconstructed.fighters.size()==2,
            "Snapshot failed to reconstruct arena");

    game.start(2,players,42);
    a.tick=0;
    a.put({3,1},qb::Floor);
    a.bombs={{1,{1,1},1,2},{2,{3,1},120,2}};
    qb::spawnAt(a.fighters[1],{3,1});
    game.step({});
    require(a.exploded==2 && a.finished && a.winner==0,"Chain explosion did not end in a draw");

    auto bridge=std::ranges::find(a.flames,qb::Cell{2,1},&qb::Flame::cell);
    require(bridge!=a.flames.end() && bridge->links==(qb::West|qb::East) && bridge->distance==1,
            "Chain reaction did not produce a connected flame");
    for (auto item : {qb::ExtraBomb,qb::Range,qb::Speed,qb::Remote,qb::Kick,qb::Vault}) {
        game.start(3,players,42);
        a.tick=0;
        a.put({2,1},item);
        a.bombs={{1,{1,1},1,5},{2,{3,1},120,2}};
        game.step({});
        require(a.exploded==1 && a.at({2,1})==qb::Floor &&
                std::ranges::find(a.flames,qb::Cell{3,1},&qb::Flame::cell)==a.flames.end(),
                "Fire crossed an item and triggered a protected bomb");
    }
    qb::wire::Writer firePacket;
    qb::wire::snapshot(firePacket,a);
    qb::wire::Reader fireReader{firePacket.data};
    auto received=qb::wire::snapshot(fireReader);
    require(!received.flames.empty() && received.flames.front().links==a.flames.front().links &&
            received.flames.back().distance==a.flames.back().distance,"LAN flame shape was lost");
    game.start(3,players,42);
    auto before = a.fighters.front();
    auto tunnel = std::ranges::find(a.tiles,qb::TunnelA)-a.tiles.begin();
    auto exit = std::find(a.tiles.begin()+tunnel+1,a.tiles.end(),qb::TunnelA)-a.tiles.begin();
    qb::Cell entry{static_cast<int>(tunnel)%a.width,static_cast<int>(tunnel)/a.width};
    qb::Cell destination{static_cast<int>(exit)%a.width,static_cast<int>(exit)/a.width};
    qb::spawnAt(before,entry);
    before.x-=550;
    before.y+=251;
    a.bombs.push_back({2,destination,120,2});
    qb::move(a,before,qb::Right);
    require(qb::standing(before)==qb::adjacent(entry,qb::Left),"Tunnel accepted a blocked exit");
    a.bombs.clear();
    qb::move(a,before,qb::Right);
    require(qb::standing(before)==destination && before.tunnelLock &&
            before.x % qb::tileUnits==23 && before.y % qb::tileUnits==763,"Tunnel lost the relative position on exit");
    qb::move(a,before,qb::Right);
    require(qb::standing(before)==destination,"Tunnel immediately sent player back");

    game.start(4,{{1,"Human"},{2,"Bot A",0,true,true},{3,"Bot B",1,true,true}},42);
    a.tick=0;
    a.flames.push_back({qb::standing(a.fighters.front()),12});
    game.step({});
    require(a.finished && !a.winner && !a.fighters.front().alive,"Round continued after last human died");

    game.start(4,players,42);
    a.tick=qb::roundTicks-1;
    game.step({});
    require(a.finished && a.winner==0,"Round timeout did not produce a draw");
}

void movement() {
    qb::Game game;
    game.start(1,{{1,"One",0,true},{2,"Two",1,true}},42);
    auto& a=game.arena;
    auto& f=a.fighters.front();
    a.tick=0;
    int start=f.x, y=f.y;
    qb::move(a,f,qb::Right);
    int partial=f.x;
    require(partial>start && partial<start+qb::tileUnits && f.y==y,"Movement immediately snapped to a tile");
    for(int tick=0;tick<6;++tick) qb::move(a,f,qb::Idle);
    require(f.x==partial && f.y==y,"Fighter drifted on release");
    qb::move(a,f,qb::Left);
    require(f.x==start,"Reversal did not apply immediately");
    for(int tick=0;tick<10;++tick) qb::move(a,f,qb::Down);
    int straight=f.y-y;
    qb::spawnAt(f,{1,1});
    a.put({2,2},qb::Floor);
    for(int tick=0;tick<10;++tick) qb::move(a,f,qb::DownRight);
    require(std::abs(std::hypot(f.y-y,f.x-start)-straight)<12,"Diagonal changes the movement speed");

    qb::spawnAt(f,{1,1});
    a.put({2,2},qb::Wall);
    f.y+=330;
    for(int tick=0;tick<19;++tick) qb::move(a,f,qb::Right);
    require(f.x>2*qb::tileUnits && f.y>y && f.y<y+330,"Grazing a corner should slide into the passage");
    qb::spawnAt(f,{1,1});
    f.y+=480;
    for(int tick=0;tick<19;++tick) qb::move(a,f,qb::Right);
    require(f.x<2*qb::tileUnits && f.y==y+480,"A head-on wall collision must not steer the fighter");
    for(int tick=0;tick<6;++tick) qb::move(a,f,qb::Up);
    for(int tick=0;tick<19;++tick) qb::move(a,f,qb::Right);
    require(f.x>2*qb::tileUnits,"Manually aligned fighter could not enter the corridor");

    qb::spawnAt(f,{1,1});
    f.x+=qb::tileUnits/2-1;
    int x=f.x;
    game.step({{qb::Idle,true}});
    require(f.x==x && a.bombs[0].cell==qb::Cell{1,1},"Bomb changed the fighter position or used the wrong tile");
    for(int tick=0;tick<15;++tick) game.step({{qb::Right}});
    for(int tick=0;tick<25;++tick) game.step({{qb::Left}});
    require(f.x>2*qb::tileUnits-30 && qb::standing(f).x>=2,"Player walked back over an armed bomb");

    a.put(qb::standing(f),qb::Speed);
    game.step({});
    require(f.pickup==qb::Speed && f.upgraded && f.pickupSerial==1 && f.speed==1,"Pickup confirmation did not record its effect");
    f.speed=4;
    a.put(qb::standing(f),qb::Speed);
    game.step({});
    require(!f.upgraded && f.speed==4 && f.pickupSerial==2,"Pickup at maximum incorrectly upgraded the fighter");
}

void idleOpponent() {
    // These maps previously produced permanent waits or two bots circling each other.
    for (auto difficulty : {qb::Difficulty::Easy,qb::Difficulty::Normal,qb::Difficulty::Hard}) {
        for (int count : {2,4}) for (unsigned seed : {1,8,9,26,49,271}) {
            qb::Game game;
            std::vector<qb::Member> party{{1,"Idle"}};
            for (int i=1;i<count;++i) party.push_back({uint32_t(i+1),"Bot",1,true,true});
            game.start(1,party,seed,difficulty);
            auto& a=game.arena;
            int lastAction=0;
            while (!a.finished) {
                auto before=a.planted;
                game.step({});
                if (before!=a.planted) lastAction=a.tick;
                require(a.tick-lastAction<12*qb::tickRate,"Bot pursuit stalled against an idle opponent");
            }
        }
    }
}

void botScenarios() {
    for (auto difficulty : {qb::Difficulty::Easy,qb::Difficulty::Normal,qb::Difficulty::Hard}) {
        qb::Game game;
        std::vector<qb::Member> party{{1,"Human",0,true},{2,"Bot",1,true,true}};
        auto scenario=[&] {
            game.start(1,party,42,difficulty);
            auto& a=game.arena;
            a.tick=4;
            std::ranges::fill(a.tiles,qb::Wall);
            a.put({17,13},qb::Floor);
            a.put({3,3},qb::Floor);
            a.put({4,3},qb::Floor);
            a.put({5,3},qb::Crate);
            qb::spawnAt(a.fighters[0],{17,13});
            qb::spawnAt(a.fighters[1],{3,3});
        };
        scenario();
        auto& a=game.arena;
        for(int tick=0;tick<240;++tick) game.step({});
        require(a.planted==0 && a.fighters[1].alive,"Bot planted a bomb in a dead end");
        scenario();
        a.put({4,3},qb::TunnelA);
        a.put({9,9},qb::TunnelA);
        a.put({9,10},qb::Floor);
        a.put({2,3},qb::Floor);
        a.put({1,3},qb::Floor);
        a.bombs={{1,{1,3},72,2},{1,{2,3},140,3}};
        for(int tick=0;tick<155;++tick) game.step({});
        require(a.exploded>=2 && a.fighters[1].alive &&
                qb::standing(a.fighters[1]).x==9,"Bot failed to escape a bomb chain through a tunnel");
        scenario();
        a.put({3,2},qb::Floor);
        a.put({2,2},qb::Floor);
        for(int tick=0;tick<185;++tick) game.step({});
        require(a.exploded>=1 && a.fighters[1].alive,"Bot failed to bomb a crate and reach cover");
    }
}

void localBots() {
    qb::Session local;
    require(local.local("Pilot",0),"Local lobby did not open");
    require(local.addresses().empty(),"Local lobby exposed a network address");
    require(local.start(),"Local lobby could not start with one human");
    require(local.arena().fighters.size()==4,"Local default did not fill up to four");
    int spawnX=local.localFighter()->x;
    local.update(1.0/qb::tickRate,qb::Right,true);
    require(local.arena().tick==1 && local.localFighter()->x>spawnX && !local.arena().bombs.empty() &&
            local.arena().bombs.front().owner==local.localId(),
            "Movement and bomb placement must work on the first tick");
    for(int tick=0;tick<qb::roundTicks && local.state()==qb::ScreenState::Playing;++tick)
        local.update(1.0/60);
    require(local.state()==qb::ScreenState::Result && local.arena().exploded>0,"Bots never played a complete round");
    local.lobby();
    local.setTarget(64);
    require(local.start(),"64-figure local game did not start");
    require(local.arena().width==35 && local.arena().fighters.size()==64,"Large arena did not initialize");
    std::vector<double> samples;
    for(int tick=0;tick<900 && local.state()==qb::ScreenState::Playing;++tick) {
        auto before=std::chrono::steady_clock::now();
        local.update(1.0/60);
        samples.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-before).count());
    }
    std::ranges::sort(samples);
    if(!samples.empty())
        std::cout << "63 bots: p95 " << samples[samples.size()*95/100] << " ms/tick, max " << samples.back() << " ms\n";
    require(local.arena().exploded>0,"Large arena bots did not detonate bombs");
}

int lan() {
    // Keep discovery isolated from any real lobby on this computer.
    qb::Session host(29641), guest(29641), late(29641);
    auto probe = qb::net::open(SOCK_STREAM);
    if (!probe || !qb::net::bind(probe, 0)) {
#ifdef _WIN32
        if (WSAGetLastError() == WSAEACCES) return 77;
#else
        if (errno == EPERM || errno == EACCES) return 77;
#endif
        require(false,"Cannot open test socket");
    }
    probe.reset();
    constexpr int port=29640;
    require(host.host("Host",0,8,port),"LAN host could not bind TCP");
    guest.scan(true);
    for(int i=0;i<30 && guest.games().empty();++i) {guest.update(.025);host.update(.025);}
    require(!guest.games().empty(),"LAN discovery did not return the loopback host");
    host.setTarget(4);
    host.setDifficulty(qb::Difficulty::Hard);
    require(guest.join("127.0.0.1:29640","Guest",1),"LAN direct connect failed");
    auto pump = [&] (int ticks) {
        for(int i=0;i<ticks;++i) {
            host.update(1.0/60); guest.update(1.0/60); late.update(1.0/60);
        }
    };
    pump(10);
    require(host.members().size()==2 && guest.members().size()==2,"Lobby roster was not synchronized");
    require(guest.pingMs().has_value() && !host.pingMs().has_value(),"Host latency was not measured for the guest");
    require(guest.difficulty()==qb::Difficulty::Hard,"Guest did not receive bot difficulty");
    require(!host.canStart(),"Host started before guest was ready");
    guest.ready();
    pump(10);
    require(host.start(),"Ready lobby did not start");
    pump(40);
    require(guest.arena().tick>0 && guest.arena().fighters.size()==4 && guest.arena().round==host.arena().round,
            "LAN guest did not receive round snapshots");
    require(late.join("127.0.0.1:29640","Late",2),"Late player could not connect");
    pump(40);
    require(late.state()==qb::ScreenState::Playing && !late.localFighter() &&
            late.arena().fighters.size()==4,"Late player did not join as spectator");
    pump(10);
    require(late.arena().find(guest.localId())->pingMs!=UINT16_MAX &&
            late.arena().find(guest.localId())->pingMs==host.arena().find(guest.localId())->pingMs,
            "Guest latency missing from spectator scoreboard");
    const auto* avatar=guest.localFighter();
    require(avatar && avatar->alive,"Guest avatar was not available at round start");
    int initialX=avatar->x, initialY=avatar->y;
    for(int i=0;i<5;++i) {
        host.update(1.0/60); guest.update(1.0/60,qb::Up); late.update(1.0/60);
    }
    pump(12);
    auto hostGuest=host.arena().find(guest.localId());
    require(hostGuest && hostGuest->x==initialX && hostGuest->y<initialY &&
            hostGuest->y>initialY-qb::tileUnits,"LAN movement did not stop inside the current tile");
    require(guest.localFighter() && guest.localFighter()->y==hostGuest->y,"LAN prediction did not reconcile");
    // Delay host reads so the entire turn, bomb press and stop arrive together.
    int oldX=hostGuest->x, oldY=hostGuest->y;
    guest.update(1./60,qb::Left,true);
    guest.update(1./60,qb::Up);
    guest.update(1./60,qb::Idle);
    require(guest.pendingBombs().size()==1 && guest.localFighter()->x==oldX-61 &&
            guest.localFighter()->y==oldY-61,"LAN client blocked on server confirmation");
    pump(10);
    hostGuest=host.arena().find(guest.localId());
    require(hostGuest->x==oldX-61 && hostGuest->y==oldY-61 && guest.pendingBombs().empty() &&
            std::ranges::count(host.arena().bombs,guest.localId(),&qb::Bomb::owner)==1,
            "Host lost a short input or applied a batch more than once");
    pump(7500);
    require(host.state()==qb::ScreenState::Result && guest.state()==qb::ScreenState::Result &&
            host.arena().winner==guest.arena().winner,"Result was not synchronized");
    host.lobby();
    pump(15);
    late.ready();
    pump(15);
    require(host.start(),"Rematch did not start with late human");
    pump(40);
    require(late.arena().tick>0 && late.localFighter() && std::ranges::count_if(host.roundMembers(),&qb::Member::bot)==1,
            "Late human failed to replace a bot at the next round");
    host.leave();
    pump(10);
    require(guest.state()==qb::ScreenState::Offline && !guest.error().empty(),"Host disconnect was not displayed");
    qb::Session large;
    require(large.host("Large",0,qb::maxPlayers,29642),"64-player host could not bind");
    std::vector<std::unique_ptr<qb::Session>> clients;
    for (int i=1;i<qb::maxPlayers;++i) {
        auto client=std::make_unique<qb::Session>();
        require(client->join("127.0.0.1:29642","Guest "+std::to_string(i),0),"64-player connection failed");
        clients.push_back(std::move(client));
    }
    auto pumpLarge = [&](int ticks) {
        for (int i=0;i<ticks;++i) {
            large.update(1.0/60);
            for (const auto& client : clients) client->update(1.0/60);
        }
    };
    pumpLarge(80);
    require(large.members().size()==64,"Host failed to admit all 64 people");
    for (const auto& client : clients) client->ready();
    pumpLarge(20);
    require(large.start(),"64-player lobby failed to start");
    pumpLarge(240);
    require(std::ranges::all_of(clients,[](const auto& client) {
        return client->arena().fighters.size()==64 && client->arena().tick>=0;
    }),"64-player snapshot distribution failed");
    return 0;
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--lan") return lan();
    delayedInputs();
    menuNavigation();
    randomMaps();
    bombMovement();
    scoring();
    gameOptions();
    mechanics();
    movement();
    botScenarios();
    idleOpponent();
    localBots();
    std::cout << "Round mechanics and local bots passed.\n";
}
