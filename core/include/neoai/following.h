// Whom the game's follow-up of an order is for: the search after a clear, the next room, a
// trap found on the way (docs/design.md, "SWAT officers"). The part that needs no engine.
#pragma once

#include <algorithm>
#include <cstdint>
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
        if (marked || Moves(type)) alone_.insert(officer);
    }
    // An order to a whole team, `members` of it: they are back with it.
    void Team(const std::vector<Officer>& members, int type) {
        // An officer's own order says nothing about the rest, whoever it went to.
        if (Moves(type) || Looks(type)) return;
        for (const Officer officer : members) alone_.erase(officer);
    }
    bool Alone(Officer officer) const { return alone_.count(officer) != 0; }

    // Of `squad`, those the follow-up of `owner`'s order may go to: `owner` alone if the order
    // was theirs alone, else everyone who has not been told something of their own since.
    std::vector<Officer> Choose(Officer owner, const std::vector<Officer>& squad) const {
        if (Alone(owner) && std::find(squad.begin(), squad.end(), owner) != squad.end()) return {owner};
        std::vector<Officer> kept;
        for (const Officer officer : squad) {
            if (!Alone(officer)) kept.push_back(officer);
        }
        return kept;
    }

private:
    // "Search Room" and the "Move..." page of one officer's menu.
    static bool Moves(int type) { return type == 36 || (type >= 91 && type <= 95); }
    // Their "Focus..." lines and "Turn Around".
    static bool Looks(int type) { return type >= 96 && type <= 101; }

    std::set<Officer> alone_;
};

}  // namespace neoai
