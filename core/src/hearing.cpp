// How well a sound carries to somebody.
#include "neoai/hearing.h"

#include <algorithm>

#include "neoai/tuning.h"

namespace neoai {
namespace {

// How far off in the open it is still heard plainly.
float PlainTo(SoundKind kind) {
    const auto& h = GetTuning().hearing;
    switch (kind) {
        case SoundKind::Creep: return h.creepCm;
        case SoundKind::Step: return h.stepCm;
        case SoundKind::Run: return GetTuning().brace.hearCm;
        case SoundKind::Door: return h.doorCm;
        default: return h.loudCm;
    }
}

}  // namespace

const char* SoundName(SoundKind kind) {
    switch (kind) {
        case SoundKind::Creep: return "crouched steps";
        case SoundKind::Step: return "steps";
        case SoundKind::Run: return "running";
        case SoundKind::Door: return "a door";
        case SoundKind::Voice: return "a voice";
        default: return "a bang";
    }
}

float SoundDistance(SoundKind kind, const SoundPath& path) {
    const auto& h = GetTuning().hearing;
    float distance = std::max(path.distance, 0.0f) * std::max(path.background, 1.0f);
    // A shot or a blast goes through a building: only the distance takes from it.
    if (path.clear || kind == SoundKind::Bang) return distance;
    distance *= h.wall;
    // A shout carries through a floor or out of a house as it does through any wall.
    if (kind == SoundKind::Voice) return distance;
    if (path.otherFloor) distance *= h.floor;
    if (path.outside) distance *= h.outside;
    return distance;
}

Heard HowHeard(SoundKind kind, const SoundPath& path) {
    Heard heard;
    heard.distance = SoundDistance(kind, path);
    const float plain = PlainTo(kind);
    if (heard.distance <= plain) {
        heard.how = Hearing::Plain;
    } else if (kind == SoundKind::Bang || heard.distance <= plain * GetTuning().hearing.faint) {
        heard.how = Hearing::Faint;
    }
    // Something faint says no more than that there is something, unless it is gunfire.
    heard.known = heard.how == Hearing::Plain || kind == SoundKind::Bang;
    heard.placed = heard.how == Hearing::Plain && (path.clear || (!path.otherFloor && !path.outside));
    return heard;
}

}  // namespace neoai
