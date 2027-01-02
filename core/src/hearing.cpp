// How well a sound carries to somebody.
#include "neoai/hearing.h"

#include <algorithm>
#include <cmath>

#include "neoai/tuning.h"

namespace neoai {
namespace {

constexpr float kBlastMuffle = 2.0f;

// What goes through a building rather than stay in its room.
bool IsLoud(SoundKind kind) { return kind == SoundKind::Break || kind == SoundKind::Bang; }

// How far off in the open it is still heard plainly.
float PlainTo(SoundKind kind) {
    const auto& h = GetTuning().hearing;
    if (kind <= SoundKind::StandJogLow) return h.stepsCm[static_cast<std::size_t>(kind)];
    switch (kind) {
        case SoundKind::Landing: return h.stepsCm.back();
        case SoundKind::Door: return h.doorCm;
        default: return h.loudCm;
    }
}

// ...and at all: of what is loud, with something in between.
float FaintTo(SoundKind kind) {
    if (kind == SoundKind::Bang) return std::max(kShotCarriesCm, PlainTo(kind));
    return PlainTo(kind) * std::max(GetTuning().hearing.faint, 1.0f);
}

// How many times as far off it sounds for what is in between.
float Muffling(SoundKind kind, const SoundPath& path) {
    if (path.clear) return 1;
    const auto& h = GetTuning().hearing;
    const float walls = WallsBetween(path);
    if (IsLoud(kind)) return std::pow(std::max(h.wallLoud, 1.0f), walls);
    const float wall = std::max(h.wall, 1.0f);
    // A shout carries through a floor or out of a house as it does through any wall.
    if (kind == SoundKind::Voice) return std::pow(wall, walls);
    float times = std::pow(wall, walls);
    if (path.floors > 0) times *= std::pow(std::max(h.floor, 1.0f), static_cast<float>(path.floors));
    if (path.outside && walls > 0) times *= std::max(h.outside, 1.0f);
    return times;
}

// Whether so much is in between that it is lost, however near. For a walk any wall is.
bool Smothered(SoundKind kind, const SoundPath& path) {
    return !path.clear && WallsBetween(path) > 0 &&
           (IsWalk(kind) || FaintTo(kind) < kLeastReachCm * Muffling(kind, path));
}

}  // namespace

const char* SoundName(SoundKind kind) {
    switch (kind) {
        case SoundKind::CrouchWalk: return "a crouched walk";
        case SoundKind::CrouchWalkLow: return "a crouched walk at low ready";
        case SoundKind::StandWalk: return "a walk";
        case SoundKind::StandWalkLow: return "a walk at low ready";
        case SoundKind::CrouchJog: return "a crouched jog";
        case SoundKind::CrouchJogLow: return "a crouched jog at low ready";
        case SoundKind::StandJog: return "a jog";
        case SoundKind::StandJogLow: return "a jog at low ready";
        case SoundKind::Landing: return "a landing";
        case SoundKind::Door: return "a door";
        case SoundKind::Voice: return "a voice";
        case SoundKind::Break: return "a door broken in";
        default: return "a bang";
    }
}

bool IsWalk(SoundKind kind) { return kind <= SoundKind::StandWalkLow; }

SoundKind StepKind(bool crouched, bool lowReady, float speed, std::optional<bool> walking) {
    // The player goes at 96 to 115 cm/s walking, 240 jogging and 288 doing so at low ready, half of it
    // crouched; the AI walk at up to 200 and jog from 240.
    constexpr float kWalksTo = 205.0f, kAimsTo = 264.0f, kCrouched = 0.5f;
    const float upright = crouched ? speed / kCrouched : speed;
    const bool walk = walking.value_or(upright <= kWalksTo);
    const bool low = lowReady || (!walk && upright > kAimsTo);
    if (walk) {
        if (crouched) return low ? SoundKind::CrouchWalkLow : SoundKind::CrouchWalk;
        return low ? SoundKind::StandWalkLow : SoundKind::StandWalk;
    }
    if (crouched) return low ? SoundKind::CrouchJogLow : SoundKind::CrouchJog;
    return low ? SoundKind::StandJogLow : SoundKind::StandJog;
}

float WallsBetween(const SoundPath& path) {
    if (path.clear) return 0;
    return static_cast<float>(path.walls + path.floors) +
           static_cast<float>(path.doors) * std::max(GetTuning().hearing.shutDoor, 0.0f);
}

float SoundDistance(SoundKind kind, const SoundPath& path) {
    const auto& h = GetTuning().hearing;
    const float distance = std::max(path.distance, 0.0f);
    // Noise round them covers what is slight or comes through a wall wherever it is made, what is
    // loud only from further off.
    const bool loud = IsLoud(kind) || (kind == SoundKind::Voice && WallsBetween(path) <= 0);
    const float over = loud ? std::min(distance, h.overMusicCm) : 0.0f;
    return (over + (distance - over) * std::max(path.background, 1.0f)) * Muffling(kind, path);
}

Heard HowHeard(SoundKind kind, const SoundPath& path) {
    Heard heard;
    heard.kind = kind;
    heard.path = path;
    heard.distance = SoundDistance(kind, path);
    if (Smothered(kind, path)) return heard;
    const float plain = PlainTo(kind);
    const bool through = WallsBetween(path) > 0;
    if (heard.distance <= plain) {
        heard.how = Hearing::Plain;
    } else if (IsLoud(kind) && !through) {
        // Nothing in between: heard wherever it is, but in loud music lost at the other end of the building.
        if (path.background <= 1 || heard.distance < kShotCarriesCm) heard.how = Hearing::Faint;
    } else if (heard.distance <= FaintTo(kind)) {
        heard.how = Hearing::Faint;
    }
    // Something faint says no more than that there is something, unless it is gunfire, or a door
    // broken in with no wall in between.
    heard.known = heard.how == Hearing::Plain ||
                  (heard.how == Hearing::Faint && (kind == SoundKind::Bang || (kind == SoundKind::Break && !through)));
    heard.placed = heard.how == Hearing::Plain &&
                   (path.clear || (!path.otherFloor && !path.outside && !path.guessed && path.floors == 0 &&
                                   path.walls + path.doors <= (IsLoud(kind) ? 0 : 1)));
    return heard;
}

SoundReach ReachThrough(SoundKind kind, const SoundPath& path) {
    if (Smothered(kind, path)) return {};
    const float times = Muffling(kind, path);
    return {PlainTo(kind) / times, FaintTo(kind) / times};
}

float ScareDistance(const Heard& heard) {
    const bool screened = !heard.path.clear && WallsBetween(heard.path) <= 0;
    return screened ? heard.distance * std::max(GetTuning().hearing.wall, 1.0f) : heard.distance;
}

float BlastDistance(const SoundPath& path) {
    if (path.clear) return path.distance;
    return path.distance * std::pow(kBlastMuffle, std::max(WallsBetween(path), 1.0f));
}

float MusicLoudness(const SoundPath& way) {
    const auto& h = GetTuning().hearing;
    SoundPath alone = way;
    alone.background = 1;
    // Walls, floors and the way out of the house take from it as they do from a door shut.
    const float distance = SoundDistance(SoundKind::Door, alone);
    if (distance <= h.musicNearCm) return 1;
    if (distance >= h.musicFarCm) return 0;
    return (h.musicFarCm - distance) / (h.musicFarCm - h.musicNearCm);
}

float MusicBackground(const SoundPath& way) {
    return 1.0f + (std::max(GetTuning().hearing.music, 1.0f) - 1.0f) * MusicLoudness(way);
}

}  // namespace neoai
