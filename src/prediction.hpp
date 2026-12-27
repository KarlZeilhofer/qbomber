#pragma once

#include "game.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <span>

namespace qb {

// TCP and WebSocket preserve order, but a single read can contain many ticks.
class InputQueue {
    std::deque<Input> pending_;
    uint32_t received_{}, applied_{};
    Direction last_{Idle};

    void append(Input input) {
        // Don't accumulate delay while stationary. Never merge button presses.
        if (!pending_.empty() && input.direction==Idle && !input.bomb && !input.remote) {
            const auto& tail=pending_.back();
            if (tail.direction==Idle && !tail.bomb && !tail.remote) pending_.pop_back();
        }
        pending_.push_back(input);
        // Keep at most 100 ms of commands after a stall. Discard stale walking
        // before actions, and never grant extra simulation steps to catch up.
        if (pending_.size()>tickRate/10) {
            auto stale=std::find_if(pending_.begin(),pending_.end()-1,
                [](const Input& i){ return !i.bomb && !i.remote; });
            pending_.erase(stale==pending_.end()-1 ? pending_.begin() : stale);
        }
    }
public:
    void receive(Input input) {
        if (input.sequence<=received_) return;
        // Protocol 7 clients before 0.9.1 sent held directions every other tick.
        if (input.sequence-received_==2)
            append({received_ ? last_ : input.direction,false,false,input.sequence-1});
        append(input);
        received_=input.sequence;
        last_=input.direction;
    }
    Input next() {
        if (pending_.empty()) return {Idle,false,false,applied_};
        Input input=pending_.front();
        pending_.pop_front();
        applied_=input.sequence;
        return input;
    }
};

// Render an interpolated step without feeding visual corrections into collisions.
class LocalMotion {
    double offsetX_{}, offsetY_{};
    int dx_{}, dy_{};
public:
    void reconcile(const Fighter& before,const Fighter& after) {
        offsetX_+=before.x-after.x;
        offsetY_+=before.y-after.y;
        if (!after.alive || before.tunnelLock!=after.tunnelLock ||
            std::hypot(offsetX_,offsetY_)>tileUnits) *this={};
    }
    void step(const Fighter& before,const Fighter& after) {
        dx_=after.x-before.x;
        dy_=after.y-before.y;
        if (!after.alive || std::abs(dx_)+std::abs(dy_)>tileUnits/2) *this={};
    }
    void update(double dt) {
        // Ease small corrections, limiting the rate so a runner doesn't reverse.
        double distance=std::hypot(offsetX_,offsetY_);
        if (distance<.5) { offsetX_=offsetY_=0; return; }
        double scale=std::max(std::exp(-18*dt),1-2.4*tileUnits*dt/distance);
        offsetX_*=scale;
        offsetY_*=scale;
    }
    Fighter render(Fighter f,double fraction) const {
        if (f.alive) {
            f.x+=int(std::lround(offsetX_-(1-fraction)*dx_));
            f.y+=int(std::lround(offsetY_-(1-fraction)*dy_));
        }
        return f;
    }
};

// Play other players back on the host's tick timeline. Packet arrival times
// can vary, and multiple snapshots can arrive in the same rendering frame.
class RemoteMotion {
    struct Sample { int tick; std::vector<Fighter> fighters; };
    std::deque<Sample> samples_;
    double cursor_{};
public:
    void accept(const Arena& view) {
        if (samples_.empty()) cursor_=view.tick-4;
        if (!samples_.empty() && samples_.back().tick==view.tick) samples_.pop_back();
        samples_.push_back({view.tick,view.fighters});
        if (samples_.size()>12) samples_.pop_front();
        // Rebase after a long interruption instead of replaying obsolete movement.
        if (view.tick-cursor_>10) cursor_=view.tick-4;
    }
    void update(double dt) {
        if (samples_.empty()) return;
        double latest=samples_.back().tick;
        cursor_=std::min(latest,cursor_+dt*tickRate);
        while (samples_.size()>1 && samples_[1].tick<=cursor_) samples_.pop_front();
    }
    void apply(std::vector<Fighter>& fighters,uint32_t ownId) const {
        if (samples_.empty()) return;
        const auto& from=samples_.front();
        const auto& to=samples_.size()>1 ? samples_[1] : from;
        double t=from.tick==to.tick ? 0 : std::clamp((cursor_-from.tick)/(to.tick-from.tick),0.,1.);
        for (size_t i=0;i<fighters.size() && i<from.fighters.size() && i<to.fighters.size();++i) {
            Fighter& f=fighters[i];
            const Fighter& a=from.fighters[i];
            const Fighter& b=to.fighters[i];
            if (f.id==ownId || !f.alive || f.id!=a.id || f.id!=b.id) continue;
            bool warp=std::abs(a.x-b.x)+std::abs(a.y-b.y)>tileUnits*3/2;
            f.x=warp ? a.x : int(std::lround(std::lerp(a.x,b.x,t)));
            f.y=warp ? a.y : int(std::lround(std::lerp(a.y,b.y,t)));
            f.moving=b.moving;
            f.facing=b.facing;
        }
    }
};

class Prediction {
    std::deque<Input> history_;
    Game shadow_;
    size_t confirmedBombs_{};
    uint32_t id_{};
public:
    const Fighter* fighter() const { return shadow_.arena.find(id_); }
    std::span<const Bomb> pendingBombs() const {
        return std::span<const Bomb>(shadow_.arena.bombs).subspan(confirmedBombs_);
    }
    void accept(const Arena& view,uint32_t id,LocalMotion& motion) {
        auto old=fighter() ? std::optional{*fighter()} : std::nullopt;
        id_=id;
        shadow_.arena=view;
        confirmedBombs_=view.bombs.size();
        auto* f=shadow_.arena.find(id);
        if (!f || !f->alive || view.finished) {
            history_.clear();
            motion={};
            return;
        }
        while (!history_.empty() && history_.front().sequence<=f->inputSequence)
            history_.pop_front();
        for (const Input& input:history_) shadow_.predict(*f,input);
        if (old) motion.reconcile(*old,*f);
    }
    void step(Input input,LocalMotion& motion) {
        auto* f=shadow_.arena.find(id_);
        if (!f || !f->alive) return;
        history_.push_back(input);
        if (history_.size()>2*tickRate) history_.pop_front();
        Fighter before=*f;
        shadow_.predict(*f,input);
        motion.step(before,*f);
    }
};
}
