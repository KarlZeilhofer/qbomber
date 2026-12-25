#pragma once

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <vector>

namespace qb {
struct Control {
    int x,y,w,h;
    bool field{};
    int group{};
    bool operator==(const Control&) const = default;
};
enum class Nav { Left, Right, Up, Down, Next, Previous };

// Nodes are sorted in reading order. Directional input never wraps. The
// preferred column survives wide buttons between two rows of smaller ones.
inline Control navigateMenu(const std::vector<Control>& nodes, Control current, Nav nav, int& column) {
    auto it=std::ranges::find(nodes,current);
    if (it==nodes.end()) return current;
    if (nav==Nav::Next || nav==Nav::Previous) {
        auto n=static_cast<int>(nodes.size());
        auto index=(static_cast<int>(it-nodes.begin())+(nav==Nav::Next?1:n-1))%n;
        column=nodes[index].x;
        return nodes[index];
    }
    bool horizontal=nav==Nav::Left || nav==Nav::Right;
    int sign=nav==Nav::Left || nav==Nav::Up ? -1 : 1;
    auto best=current;
    int distance=1000000;
    for (auto c:nodes) {
        int dx=c.x-current.x, dy=c.y-current.y;
        bool sameRow=std::abs(dy)<=5;
        int cost;
        if (horizontal) {
            if (sign*dx<=0) continue;
            if (sameRow) cost=std::abs(dx);
            else if (current.group && c.group && current.group!=c.group)
                cost=10000+std::abs(dy)*10+std::abs(dx);
            else continue;
        } else {
            if (sameRow || sign*dy<=0) continue;
            if (current.group && c.group && current.group!=c.group) continue;
            cost=std::abs(dy)*1000+std::abs(c.x-column);
        }
        if (cost<distance) { best=c; distance=cost; }
    }
    if (horizontal) column=best.x;
    return best;
}
}
