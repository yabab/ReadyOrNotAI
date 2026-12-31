// Counts walls through the real geometry of the game's levels with the core's own rule
// (neoai/walls.h, neoai/hearing.h) and says how right it is, what it costs and how much the straight
// line matters. Run by wallcount.ps1; exit 1 when the count has got worse.
//
// "Truth" for a line: every face on it is looked at with nine parallel rays, 60 cm apart. Where seven of
// them are stopped too it is a wall or a floor, and those within its depth are one.
#include <cstdio>
#include <functional>
#include <queue>
#include <random>

#include "neoai/hearing.h"
#include "neoai/tuning.h"
#include "neoai/walls.h"
#include "scene.h"

using namespace neoai;

namespace {

bool Soft(int surface) {  // as in mod\src\walls.cpp
    for (const int soft : {15, 16, 18, 19, 25, 49, 50, 51, 52}) {
        if (surface == soft) return true;
    }
    return false;
}

struct Way {
    SoundPath path;
    int traces = 0;
};

Way Measure(const Scene& scene, const Place& self, const Place& sound,
            const std::function<bool(const SoundPath&)>& lost) {
    Way way;
    way.path.distance = Len(sound.eyes - self.eyes);
    Hit hit;
    way.traces = 1;
    if (!scene.Ray(self.eyes, sound.eyes, hit)) return way;
    way.path.clear = false;
    way.path.otherFloor = std::fabs(self.eyes.z - sound.eyes.z) > 200;
    way.path.outside = self.outside != sound.outside;
    WallCount count(self.eyes, sound.eyes);
    for (bool first = true; !count.Done() && !lost(way.path) && way.traces < 24; first = false) {
        if (!first) {
            ++way.traces;
            if (!scene.Ray(self.eyes, sound.eyes, hit, count.Along())) break;
        }
        const Solid& solid = scene.solids[hit.solid];
        Obstacle met;
        met.along = hit.along;
        met.normal = hit.normal;
        met.building = !Soft(hit.surface);
        met.Measure(solid.x, solid.y, solid.z);
        count.Meet(met);
        way.path.walls = count.Walls();
        way.path.floors = count.Floors();
    }
    return way;
}

Way Measure(const Scene& scene, const Place& self, const Place& sound, SoundKind kind) {
    return Measure(scene, self, sound, [kind](const SoundPath& path) { return HowHeard(kind, path).how == Hearing::Nothing; });
}

int Truth(const Scene& scene, const Vec3& from, const Vec3& to) {
    struct {
        bool any = false;
        Hit hit;
    } last[2];
    int count = 0;
    float past = 0;
    Hit hit;
    for (int i = 0; i < 60 && scene.Ray(from, to, hit, past); ++i) {
        past = hit.along + 1;
        if (Soft(hit.surface)) continue;
        const bool flat = std::fabs(hit.normal.z) > 0.7f;
        auto& before = last[flat];
        const float apart = std::fabs(Dot(hit.at - before.hit.at, before.hit.normal));
        if (before.any && apart < (flat ? WallCount::kSlabDeep : WallCount::kWallDeep)) continue;
        const Vec3 side = Norm(Cross(hit.normal, flat ? Vec3{0, 1, 0} : Vec3{0, 0, 1}));
        const Vec3 up = flat ? Cross(hit.normal, side) : Vec3{0, 0, 1};
        int stopped = 0;
        for (const float x : {-60.0f, 0.0f, 60.0f}) {
            for (const float y : {-60.0f, 0.0f, flat ? 60.0f : 40.0f}) {
                const Vec3 at = hit.at + side * x + up * y;
                Hit through;
                stopped += scene.Ray(at + hit.normal * 35, at - hit.normal * 35, through) && !Soft(through.surface);
            }
        }
        if (stopped < 7) continue;
        before.any = true;
        before.hit = hit;
        ++count;
    }
    return count;
}

bool Check(const char* name, const Scene& scene) {
    const int all = static_cast<int>(scene.places.size());
    std::mt19937 random(7);
    const auto pairs = [&](int wanted, float farthest) {
        std::vector<std::pair<int, int>> out;
        for (int i = 0; i < 100 * wanted && static_cast<int>(out.size()) < wanted; ++i) {
            const int a = static_cast<int>(random() % all), b = static_cast<int>(random() % all);
            const float distance = Len(scene.places[a].eyes - scene.places[b].eyes);
            if (a == b || distance < 150 || distance > farthest) continue;
            if (scene.places[a].outside && scene.places[b].outside) continue;
            out.emplace_back(a, b);
        }
        return out;
    };
    std::printf("== %s: %d places\n", name, all);

    int near = 0, none = 0, missed = 0, invented = 0, error = 0, traces = 0;
    const auto lines = pairs(6000, 3000);
#pragma omp parallel for schedule(dynamic, 64) reduction(+ : near, none, missed, invented, error, traces)
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        const Place &a = scene.places[lines[i].first], &b = scene.places[lines[i].second];
        const Way way = Measure(scene, a, b, [](const SoundPath&) { return false; });
        const int counted = way.path.walls + way.path.floors, truth = Truth(scene, a.eyes, b.eyes);
        near += std::abs(counted - truth) <= 1;
        error += counted - truth;
        traces += way.traces;
        none += truth == 0;
        invented += truth == 0 && counted > 0;
        missed += truth > 0 && counted == 0;
    }
    const double n = static_cast<double>(lines.size());
    std::printf("  right to within one on %.0f%% of lines, %+.2f on average; one found where there is none on %.1f%%, "
                "none where there is on %.1f%%; %.1f traces to count them all\n",
                100 * near / n, error / n, 100 * invented / n, 100 * missed / n, traces / n);

    for (const SoundKind kind : {SoundKind::Step, SoundKind::Run, SoundKind::Door, SoundKind::Voice, SoundKind::Break,
                                 SoundKind::Bang}) {
        const bool loud = kind == SoundKind::Break || kind == SoundKind::Bang;
        const auto some = pairs(3000, loud ? kShotCarriesCm : ReachThrough(kind, {}).faint);
        int cost = 0, heard = 0, plain = 0, placed = 0;
#pragma omp parallel for schedule(dynamic, 64) reduction(+ : cost, heard, plain, placed)
        for (int i = 0; i < static_cast<int>(some.size()); ++i) {
            const Way way = Measure(scene, scene.places[some[i].first], scene.places[some[i].second], kind);
            const Heard how = HowHeard(kind, way.path);
            cost += way.traces;
            heard += how.how != Hearing::Nothing;
            plain += how.how == Hearing::Plain;
            placed += how.placed;
        }
        const double k = static_cast<double>(some.size());
        std::printf("  %-16s %.1f traces; of those it would reach in the open %.0f%% hear it, %.0f%% plainly, %.0f%% can place it\n",
                    SoundName(kind), cost / k, 100 * heard / k, 100 * plain / k, 100 * placed / k);
    }

    // A firefight: 25 people within 25 m, eight of them shooting, and nothing remembered.
    std::vector<int> shots;
    for (int fight = 0; fight < 150; ++fight) {
        const int middle = static_cast<int>(random() % all);
        std::vector<int> there;
        for (int i = 0; i < all; ++i) {
            if (Len(scene.places[i].eyes - scene.places[middle].eyes) < 2500) there.push_back(i);
        }
        if (there.size() < 25) continue;
        std::shuffle(there.begin(), there.end(), random);
        for (int shooter = 0; shooter < 8; ++shooter) {
            int cost = 0;
            for (int i = 0; i < 25; ++i) {
                if (i != shooter) cost += Measure(scene, scene.places[there[i]], scene.places[there[shooter]], SoundKind::Bang).traces;
            }
            shots.push_back(cost);
        }
    }
    if (!shots.empty()) {
        std::sort(shots.begin(), shots.end());
        double sum = 0;
        for (const int cost : shots) sum += cost;
        std::printf("  one shot and 24 listeners: %.0f traces on average, %d at most\n", sum / shots.size(), shots.back());
    }

    // Round corners with every door open: the shortest way over clear lines from place to place.
    std::vector<std::vector<std::pair<int, float>>> open(all);
#pragma omp parallel for schedule(dynamic, 8)
    for (int a = 0; a < all; ++a) {
        for (int b = 0; b < all; ++b) {
            if (a == b || Len(scene.places[a].eyes - scene.places[b].eyes) > 1000) continue;
            const Way way = Measure(scene, scene.places[a], scene.places[b], [](const SoundPath& path) { return WallsBetween(path) > 0; });
            if (WallsBetween(way.path) == 0) open[a].emplace_back(b, way.path.distance);
        }
    }
    const float within = ReachThrough(SoundKind::Run, {}).plain;
    int reachable = 0, runner = 0, shot = 0;
    for (int k = 0; k < 300; ++k) {
        const int a = static_cast<int>(random() % all);
        if (scene.places[a].outside) continue;
        std::vector<float> far(all, 1e9f);
        std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> next;
        far[a] = 0;
        next.emplace(0.0f, a);
        while (!next.empty()) {
            const auto [distance, i] = next.top();
            next.pop();
            if (distance > far[i] || distance > within) continue;
            for (const auto& [to, step] : open[i]) {
                if (distance + step < far[to]) next.emplace(far[to] = distance + step, to);
            }
        }
        for (int b = 0; b < all; ++b) {
            if (b == a || scene.places[b].outside || far[b] > within) continue;
            ++reachable;
            runner += HowHeard(SoundKind::Run, Measure(scene, scene.places[a], scene.places[b], SoundKind::Run).path).how != Hearing::Plain;
            shot += HowHeard(SoundKind::Bang, Measure(scene, scene.places[a], scene.places[b], SoundKind::Bang).path).how != Hearing::Plain;
        }
    }
    std::printf("  round corners: of two places indoors within %.0f m by open doors, running is not heard plainly from one to the "
                "other in %.0f%%, a shot in %.0f%%\n",
                within / 100, 100.0 * runner / std::max(reachable, 1), 100.0 * shot / std::max(reachable, 1));

    // 82 to 92%, 0.1 to 0.7% and +0.4 to +0.7 when this was written.
    const bool good = near > 0.78 * n && missed < 0.02 * n && std::abs(error / n) < 0.8;
    if (!good) std::printf("  WORSE than it was: look at the sizes in neoai/walls.h\n");
    return good;
}

}  // namespace

int main(int count, char** args) {
    bool good = count > 1;
    for (int i = 1; i < count; ++i) {
        Scene scene;
        if (!scene.Load(args[i])) {
            std::printf("cannot read %s\n", args[i]);
            return 1;
        }
        good = Check(args[i], scene) && good;
    }
    return good ? 0 : 1;
}
