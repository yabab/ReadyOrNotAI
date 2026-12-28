// Whom the game's follow-up of an order is for: the search after a clear, the next room, a
// trap found on the way (docs/design.md, "SWAT officers"). The part that needs no engine.
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace neoai {

class Following {
public:
    using Officer = std::uintptr_t;  // whatever tells one from another

    // An order of `type` (an ESwatCommand) that reached `officer` alone. `marked`: one of the
    // team's orders; else one from their own menu.
    void One(Officer officer, bool marked, int type) {
        // Their own menu also holds things that do not take them off what they are doing.
        if (marked || Moves(type)) {
            alone_.insert(officer);
            order_[officer] = ++orders_;
        }
    }
    // An order to a whole team, `members` of it: they are back with it.
    void Team(const std::vector<Officer>& members, int type) {
        // An officer's own order says nothing about the rest, whoever it went to.
        if (Moves(type) || Looks(type)) return;
        ++orders_;
        for (const Officer officer : members) {
            alone_.erase(officer);
            order_[officer] = orders_;
        }
    }
    bool Alone(Officer officer) const { return alone_.count(officer) != 0; }

    // Of `squad`, those the follow-up of `owner`'s order may go to: whoever that order was
    // given to and has not been told something else since. An order one officer of a team got
    // on their own is theirs alone; one given to Red is not Blue's. `owner` never ordered:
    // everyone who was not ordered either, or has only had the team's.
    std::vector<Officer> Choose(Officer owner, const std::vector<Officer>& squad) const {
        const auto mine = order_.find(owner);
        std::vector<Officer> kept;
        for (const Officer officer : squad) {
            const auto theirs = order_.find(officer);
            const bool same = mine == order_.end() ? !Alone(officer)
                                                   : theirs != order_.end() && theirs->second == mine->second;
            if (same) kept.push_back(officer);
        }
        return kept;
    }

private:
    // "Search Room" and the "Move..." page of one officer's menu.
    static bool Moves(int type) { return type == 36 || (type >= 91 && type <= 95); }
    // Their "Focus..." lines and "Turn Around".
    static bool Looks(int type) { return type >= 96 && type <= 101; }

    std::set<Officer> alone_;           // the last order each of these got was theirs alone
    std::map<Officer, unsigned> order_;  // which order each is on
    unsigned orders_ = 0;
};

}  // namespace neoai
