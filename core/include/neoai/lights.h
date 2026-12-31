// What the lights and lasers on an officer's gun are to do, from what the squad leader's do. The
// part that needs no engine.
#pragma once

#include <cstddef>
#include <vector>

namespace neoai::lights {

enum class Kind { Light, Laser, InfraredLaser };

struct Emitter {
    Kind kind = Kind::Light;
    bool on = false;
};

struct Switch {
    std::size_t emitter = 0;  // the officer's, by its place in their list
    bool on = false;
};

// What the officer has to switch to show what the leader shows. Each kind goes by its own: a
// visible laser is no answer to an infrared one, nor the other way round. A gun of the leader's
// without a light says nothing about lights, and one without a laser of either kind nothing about
// lasers: the officer's then stay as they are. Of several of a kind an officer uses the first.
inline std::vector<Switch> Follow(const std::vector<Emitter>& leader, const std::vector<Emitter>& officer) {
    bool light = false, laser = false;  // whether the leader has any
    bool on[3] = {};
    for (const Emitter& one : leader) {
        (one.kind == Kind::Light ? light : laser) = true;
        if (one.on) on[static_cast<int>(one.kind)] = true;
    }
    std::vector<Switch> out;
    bool done[3] = {};
    for (std::size_t i = 0; i < officer.size(); ++i) {
        const int kind = static_cast<int>(officer[i].kind);
        if (done[kind]) continue;
        done[kind] = true;
        if (!(officer[i].kind == Kind::Light ? light : laser)) continue;
        if (officer[i].on != on[kind]) out.push_back({i, on[kind]});
    }
    return out;
}

}  // namespace neoai::lights
