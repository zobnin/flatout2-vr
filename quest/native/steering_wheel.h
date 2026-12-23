#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace quest::cockpit {
struct SteeringWheel {
    struct Vertex {
        std::array<float, 3> position, normal;
        float u, v;
        float radius() const { return std::hypot(position[0], position[1]); }
    };
    static_assert(sizeof(Vertex) == 32);

    std::vector<Vertex> vertices;
    std::vector<uint16_t> indices;

    // The source buffers also hold other car parts. Cache only this draw's
    // ranges, so a buffer reused or changed in place cannot leave a stale wheel.
    bool update(const uint8_t* data, unsigned available, const uint16_t* src, unsigned size, bool strip) {
        if (size < 3 || size > 1536 || (!strip && size % 3)) return false;
        const unsigned first = *std::min_element(src, src + size);
        if (first >= available || available - first > 512) return false;
        const auto count = available - first;
        data += first * sizeof(Vertex);
        if (count == sourceCount && strip == sourceStrip && size == sourceIndices.size() &&
            !std::memcmp(vertices.data(), data, count * sizeof(Vertex)) &&
            !std::memcmp(sourceIndices.data(), src, size * sizeof(uint16_t))) return true;

        sourceCount = 0;
        vertices.resize(count);
        std::memcpy(vertices.data(), data, count * sizeof(Vertex));
        indices.clear();
        for (unsigned i = 0; i + 2 < size; i += strip ? 1 : 3) {
            unsigned a = src[i] - first, b = src[i+1] - first, c = src[i+2] - first;
            if (a >= count || b >= count || c >= count) return false;
            if (a == b || b == c || c == a) continue; // strip connectors still count for parity
            if (strip && (i & 1)) std::swap(a,b);
            indices.insert(indices.end(), {uint16_t(a), uint16_t(b), uint16_t(c)});
        }
        if (!refine()) return false;
        sourceIndices.assign(src, src + size);
        sourceCount = count;
        sourceStrip = strip;
        return true;
    }

private:
    unsigned sourceCount{};
    bool sourceStrip{};
    std::vector<uint16_t> sourceIndices;

    // The steering axis is local Z. Move the chord midpoint out to the
    // mean radius, including on diagonals between different rim rings.
    uint16_t midpoint(const Vertex& a, const Vertex& b) {
        Vertex v{};
        float norm2 = 0;
        for (int k = 0; k < 3; ++k) {
            v.position[k] = (a.position[k] + b.position[k]) * .5f;
            v.normal[k] = a.normal[k] + b.normal[k];
            norm2 += v.normal[k] * v.normal[k];
        }
        const float scale = (a.radius() + b.radius()) * .5f / v.radius();
        v.position[0] *= scale;
        v.position[1] *= scale;
        if (norm2 > 1.e-8f) {
            const float inv = 1.f / std::sqrt(norm2);
            for (auto& n : v.normal) n *= inv;
        } else v.normal = a.normal;
        v.u = (a.u + b.u) * .5f;
        v.v = (a.v + b.v) * .5f;
        vertices.push_back(v);
        return uint16_t(vertices.size() - 1);
    }

    struct Edge { uint16_t a, b; float length2; };

    bool split(Edge edge, uint16_t mid) {
        // An earlier split may have moved this edge to a new triangle.
        for (size_t i = 0; i < indices.size(); i += 3) {
            for (int j = 0; j < 3; ++j) {
                const auto next = i + (j+1)%3;
                if (indices[i+j] != edge.a || indices[next] != edge.b) continue;
                indices[next] = mid;
                indices.insert(indices.end(), {mid, edge.b, indices[i+(j+2)%3]});
                return true;
            }
        }
        return false;
    }

    bool refine() {
        // All stock wheels have a 13-17 cm rim and a hub within 5 cm.
        // Spend one extra triangle per original face on the longest rim
        // edges. Split both sides together, even across duplicated UV seams.
        const size_t faces = indices.size()/3;
        if (!faces || faces % 2) return false;
        std::vector<Edge> edges;
        for (size_t i = 0; i < indices.size(); i += 3) {
            const auto* t = indices.data() + i;
            if (std::any_of(t, t+3, [&](auto v) { return vertices[v].radius() < .1f; })) continue;
            for (int j = 0; j < 3; ++j) {
                const auto a = t[j], b = t[(j+1)%3];
                float length2 = 0;
                for (int k = 0; k < 3; ++k) {
                    const float d = vertices[a].position[k] - vertices[b].position[k];
                    length2 += d*d;
                }
                if (!(length2 < .12f*.12f)) return false;
                edges.push_back({a,b,length2});
            }
        }
        if (edges.size() < faces) return false;
        const auto endpoints = [&](Edge e) {
            return std::minmax(vertices[e.a].position, vertices[e.b].position);
        };
        std::sort(edges.begin(), edges.end(), [&](Edge a, Edge b) {
            return a.length2 != b.length2 ? a.length2 > b.length2 : endpoints(a) < endpoints(b);
        });
        indices.reserve(faces * 6);
        for (size_t i = 0; i < faces; i += 2) {
            const auto a = edges[i], b = edges[i+1];
            if (endpoints(a) != endpoints(b)) return false;
            const auto m = midpoint(vertices[a.a], vertices[a.b]);
            const auto n = a.a == b.b && a.b == b.a ? m : midpoint(vertices[b.a], vertices[b.b]);
            if (!split(a,m) || !split(b,n)) return false;
        }
        return true;
    }
};
} // namespace quest::cockpit
