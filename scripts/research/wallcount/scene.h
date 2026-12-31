// The solid geometry LevelSolids wrote, and rays through it.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

#include "neoai/core.h"

using neoai::Vec3;

inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float Len(const Vec3& a) { return std::sqrt(Dot(a, a)); }
inline Vec3 Norm(const Vec3& a) {
    const float length = Len(a);
    return length > 0 ? a * (1 / length) : a;
}
inline float Axis(const Vec3& a, int i) { return i == 0 ? a.x : i == 1 ? a.y : a.z; }

struct Solid {
    std::string mesh, owner;
    Vec3 middle, x, y, z;  // its box: half of each side, as it stands in the world
};
struct Place {
    Vec3 at;  // of the game's threat awareness point
    std::string room;
    bool outside = false;
    Vec3 eyes;  // of somebody standing there
};
struct Hit {
    float along = 0;
    Vec3 at, normal;
    int solid = -1;
    int surface = 0;
};

class Scene {
public:
    std::vector<Solid> solids;
    std::vector<Place> places;

    bool Load(const char* path) {
        std::ifstream file(path, std::ios::binary);
        if (!file) return false;
        const auto read = [&](void* to, std::size_t bytes) {
            file.read(static_cast<char*>(to), static_cast<std::streamsize>(bytes));
        };
        const auto text = [&] {
            std::uint16_t length = 0;
            read(&length, 2);
            std::string s(length, 0);
            read(s.data(), length);
            return s;
        };
        for (;;) {
            std::uint8_t kind = 0;
            read(&kind, 1);
            if (!file || kind == 0) break;
            if (kind == 2) {
                Place place;
                read(&place.at, 12);
                place.room = text();
                std::uint8_t outside = 0;
                read(&outside, 1);
                place.outside = outside != 0;
                places.push_back(place);
                continue;
            }
            Solid solid;
            solid.mesh = text();
            solid.owner = text();
            read(&solid.middle, 48);
            std::int32_t count = 0;
            read(&count, 4);
            for (int i = 0; i < count; ++i) {
                Triangle t;
                std::uint8_t surface = 0;
                read(&surface, 1);
                read(&t.a, 36);
                t.surface = surface;
                t.solid = static_cast<int>(solids.size());
                if (Len(Cross(t.b - t.a, t.c - t.a)) > 1e-3f) triangles_.push_back(t);
            }
            solids.push_back(solid);
        }
        order_.resize(triangles_.size());
        middles_.resize(triangles_.size());
        for (std::size_t i = 0; i < triangles_.size(); ++i) {
            order_[i] = static_cast<int>(i);
            middles_[i] = (triangles_[i].a + triangles_[i].b + triangles_[i].c) * (1 / 3.0f);
        }
        nodes_.reserve(triangles_.size());
        nodes_.push_back({});
        Build(0, 0, static_cast<int>(order_.size()));
        middles_ = {};
        for (Place& place : places) {
            Hit floor;
            const bool found = Ray(place.at + Vec3{0, 0, 30}, place.at + Vec3{0, 0, -250}, floor) && floor.normal.z > 0;
            place.eyes = {place.at.x, place.at.y, (found ? floor.at.z : place.at.z - 40) + 165};
        }
        return !places.empty();
    }

    // The nearest face between `from` and `to`, at least `past` cm along.
    bool Ray(const Vec3& from, const Vec3& to, Hit& hit, float past = 0) const {
        const float length = Len(to - from);
        if (length < 1e-3f) return false;
        const Vec3 way = (to - from) * (1 / length);
        float best = length;
        bool any = false;
        int stack[128], top = 0;
        stack[top++] = 0;
        while (top) {
            const Node& node = nodes_[stack[--top]];
            float near = past, far = best;
            for (int i = 0; i < 3; ++i) {
                const float inverse = 1 / Axis(way, i);
                float a = (Axis(node.low, i) - Axis(from, i)) * inverse, b = (Axis(node.high, i) - Axis(from, i)) * inverse;
                if (a > b) std::swap(a, b);
                if (a == a) near = std::max(near, a);  // not NaN
                if (b == b) far = std::min(far, b);
            }
            if (near > far + 1e-3f) continue;
            if (node.count == 0) {
                stack[top++] = node.first;
                stack[top++] = node.first + 1;
                continue;
            }
            for (int i = node.first; i < node.first + node.count; ++i) {
                const Triangle& t = triangles_[order_[i]];
                const Vec3 one = t.b - t.a, other = t.c - t.a, p = Cross(way, other);
                const float det = Dot(one, p);
                if (std::fabs(det) < 1e-7f) continue;
                const Vec3 s = from - t.a;
                const float u = Dot(s, p) / det;
                if (u < 0 || u > 1) continue;
                const Vec3 q = Cross(s, one);
                const float v = Dot(way, q) / det;
                if (v < 0 || u + v > 1) continue;
                const float along = Dot(other, q) / det;
                if (along <= past || along >= best) continue;
                best = along;
                any = true;
                // Unreal's faces look the way this points.
                hit = {along, from + way * along, Norm(Cross(other, one)), t.solid, t.surface};
            }
        }
        return any;
    }

private:
    struct Triangle {
        Vec3 a, b, c;
        int solid = 0, surface = 0;
    };
    struct Node {
        Vec3 low, high;
        int first = 0, count = 0;  // no count: its two halves, the first at `first`
    };

    void Build(int node, int first, int count) {
        Vec3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f}, from = low, to = high;
        const auto grow = [](Vec3& a, Vec3& b, const Vec3& p) {
            a = {std::min(a.x, p.x), std::min(a.y, p.y), std::min(a.z, p.z)};
            b = {std::max(b.x, p.x), std::max(b.y, p.y), std::max(b.z, p.z)};
        };
        for (int i = first; i < first + count; ++i) {
            const Triangle& t = triangles_[order_[i]];
            for (const Vec3& p : {t.a, t.b, t.c}) grow(low, high, p);
            grow(from, to, middles_[order_[i]]);
        }
        const Vec3 size = to - from;
        const int axis = size.x > size.y ? (size.x > size.z ? 0 : 2) : (size.y > size.z ? 1 : 2);
        nodes_[node] = {low, high, first, count};
        if (count <= 4 || Axis(size, axis) < 1e-3f) return;
        const int middle = first + count / 2;
        std::nth_element(order_.begin() + first, order_.begin() + middle, order_.begin() + first + count,
                         [&](int a, int b) { return Axis(middles_[a], axis) < Axis(middles_[b], axis); });
        const int half = static_cast<int>(nodes_.size());
        nodes_.push_back({});
        nodes_.push_back({});
        nodes_[node].first = half;
        nodes_[node].count = 0;
        Build(half, first, middle - first);
        Build(half + 1, middle, first + count - middle);
    }

    std::vector<Triangle> triangles_;
    std::vector<Node> nodes_;
    std::vector<int> order_;
    std::vector<Vec3> middles_;
};
