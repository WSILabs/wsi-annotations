// Concave hull (P7), validity and make_valid (P8), affine transforms (P9).
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <queue>
#include <stdexcept>
#include <unordered_map>
#include <vector>

#include "internal.hpp"

namespace wsiannotations::geometry {

using namespace detail;

namespace {

// ---- Delaunay triangulation (Bowyer-Watson, walking point location) ----

double cross(const Point& o, const Point& a, const Point& b) {
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

class Delaunay {
public:
    struct Tri {
        int v[3];
        int n[3];  // the neighbor across the edge opposite v[i]; -1 for none
        bool alive = true;
    };

    explicit Delaunay(std::vector<Point> input) {
        std::sort(input.begin(), input.end(),
                  [](const Point& a, const Point& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
        input.erase(std::unique(input.begin(), input.end()), input.end());
        pts_ = std::move(input);
        n_ = int(pts_.size());
        if (n_ < 3) return;
        double x0 = pts_[0].x, x1 = x0, y0 = pts_[0].y, y1 = y0;
        for (const Point& p : pts_) {
            x0 = std::min(x0, p.x);
            x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y);
            y1 = std::max(y1, p.y);
        }
        const double d = std::max(x1 - x0, y1 - y0), mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
        if (d == 0) return;
        // A triangle far around everything (counter-clockwise), removed at the end.
        pts_.push_back({mx - 1e4 * d, my - 1e4 * d});
        pts_.push_back({mx + 1e4 * d, my - 1e4 * d});
        pts_.push_back({mx, my + 1e4 * d});
        tris_.push_back({{n_, n_ + 1, n_ + 2}, {-1, -1, -1}});
        for (int i = 0; i < n_; ++i) insert(i);
    }

    const std::vector<Point>& points() const { return pts_; }
    const std::vector<Tri>& triangles() const { return tris_; }
    bool isSuper(int v) const { return v >= n_; }

private:
    bool inCircle(const Tri& t, const Point& p) const {
        const Point &a = pts_[t.v[0]], &b = pts_[t.v[1]], &c = pts_[t.v[2]];
        const double ax = a.x - p.x, ay = a.y - p.y, bx = b.x - p.x, by = b.y - p.y, cx = c.x - p.x, cy = c.y - p.y;
        const double det = (ax * ax + ay * ay) * (bx * cy - cx * by) - (bx * bx + by * by) * (ax * cy - cx * ay) +
                           (cx * cx + cy * cy) * (ax * by - bx * ay);
        return det > 0;
    }

    int locate(const Point& p) const {
        int t = last_;
        for (size_t steps = 0; steps < 4 * tris_.size() + 16; ++steps) {
            const Tri& tri = tris_[size_t(t)];
            bool moved = false;
            for (int k = 0; k < 3; ++k) {
                const Point& a = pts_[tri.v[(k + 1) % 3]];
                const Point& b = pts_[tri.v[(k + 2) % 3]];
                if (cross(a, b, p) < 0 && tri.n[k] >= 0) {
                    t = tri.n[k];
                    moved = true;
                    break;
                }
            }
            if (!moved) return t;
        }
        for (size_t i = 0; i < tris_.size(); ++i) {  // walking failed (degenerate): search
            const Tri& tri = tris_[i];
            if (!tri.alive) continue;
            bool in = true;
            for (int k = 0; k < 3 && in; ++k)
                in = cross(pts_[tri.v[(k + 1) % 3]], pts_[tri.v[(k + 2) % 3]], p) >= 0;
            if (in) return int(i);
        }
        return last_;
    }

    void insert(int i) {
        const Point& p = pts_[size_t(i)];
        const int start = locate(p);
        // The cavity: triangles whose circumcircle holds p, found through neighbors.
        std::vector<int> bad{start}, stack{start};
        mark_.resize(tris_.size(), -1);
        mark_[size_t(start)] = i;
        while (!stack.empty()) {
            const int t = stack.back();
            stack.pop_back();
            for (int k = 0; k < 3; ++k) {
                const int nb = tris_[size_t(t)].n[k];
                if (nb < 0 || mark_[size_t(nb)] == i || !inCircle(tris_[size_t(nb)], p)) continue;
                mark_[size_t(nb)] = i;
                bad.push_back(nb);
                stack.push_back(nb);
            }
        }
        // Its boundary edges, each fanned to p.
        std::unordered_map<int, int> byFirst, bySecond;
        std::vector<int> made;
        for (int t : bad) {
            for (int k = 0; k < 3; ++k) {
                const int nb = tris_[size_t(t)].n[k];
                if (nb >= 0 && mark_[size_t(nb)] == i) continue;
                const int a = tris_[size_t(t)].v[(k + 1) % 3], b = tris_[size_t(t)].v[(k + 2) % 3];
                const int id = int(tris_.size());
                tris_.push_back({{a, b, i}, {-1, -1, nb}});
                mark_.push_back(-1);
                if (nb >= 0)
                    for (int& back : tris_[size_t(nb)].n)
                        if (back == t) back = id;
                byFirst[a] = id;
                bySecond[b] = id;
                made.push_back(id);
            }
        }
        for (int id : made) {
            Tri& tri = tris_[size_t(id)];
            tri.n[0] = byFirst.at(tri.v[1]);   // across (b, p): the fan triangle starting at b
            tri.n[1] = bySecond.at(tri.v[0]);  // across (p, a): the fan triangle ending at a
        }
        for (int t : bad) tris_[size_t(t)].alive = false;
        last_ = made.empty() ? last_ : made.back();
    }

    std::vector<Point> pts_;
    std::vector<Tri> tris_;
    std::vector<int> mark_;
    int n_ = 0, last_ = 0;
};

std::vector<Point> allVertices(const Shape& s) {
    std::vector<Point> pts = s.points;
    for (const Line& l : s.lines) pts.insert(pts.end(), l.begin(), l.end());
    for (const Polygon& poly : s.areas)
        for (const Ring& r : poly) pts.insert(pts.end(), r.begin(), r.end());
    return pts;
}

// ---- validity ----

struct RingSeg {
    P a, b;
    size_t ring, index;
};

// Winding test of one ring: 0 outside, 1 on it, 2 inside.
int inRing(const P& p, const C::Path64& ring) {
    int w = 0;
    for (size_t i = 0, n = ring.size(); i < n; ++i) {
        const P& a = ring[i];
        const P& b = ring[(i + 1) % n];
        if (onSegment(p, a, b)) return 1;
        if (a.y <= p.y) {
            if (b.y > p.y && orient(a, b, p) > 0) ++w;
        } else if (b.y <= p.y && orient(a, b, p) < 0) {
            --w;
        }
    }
    return w != 0 ? 2 : 0;
}

// A vertex of `inner` that isn't on `outer`, or the first vertex.
P offBoundaryVertex(const C::Path64& inner, const C::Path64& outer) {
    for (const P& p : inner)
        if (inRing(p, outer) != 1) return p;
    return inner.front();
}

// A ring on the grid, without repeated consecutive vertices: zero-length edges don't make a
// ring invalid (as GEOS).
C::Path64 ringPath(const Ring& r) {
    C::Path64 path = toPath(r, true, Frame(Units{}));
    path.erase(std::unique(path.begin(), path.end()), path.end());
    while (path.size() > 1 && path.front() == path.back()) path.pop_back();
    return path;
}

bool crossesOrOverlaps(const P& a, const P& b, const P& c, const P& d) {
    const int o1 = orient(a, b, c), o2 = orient(a, b, d), o3 = orient(c, d, a), o4 = orient(c, d, b);
    if (o1 * o2 < 0 && o3 * o4 < 0) return true;  // a proper crossing
    if (o1 == 0 && o2 == 0) {                      // collinear: overlapping for more than a point?
        const bool vertical = a.x == b.x && c.x == d.x;
        const int64_t lo = vertical ? std::max(std::min(a.y, b.y), std::min(c.y, d.y)) : std::max(std::min(a.x, b.x), std::min(c.x, d.x));
        const int64_t hi = vertical ? std::min(std::max(a.y, b.y), std::max(c.y, d.y)) : std::min(std::max(a.x, b.x), std::max(c.x, d.x));
        return lo < hi;
    }
    return false;
}

Validity invalid(const char* reason, const P& at) { return {false, reason, fromPoint(at)}; }

}  // namespace

Ring concaveHull(const Shape& s, double ratio) {
    if (!(ratio >= 0 && ratio <= 1)) throw std::invalid_argument("the ratio must be between 0 and 1");
    const std::vector<Point> pts = allVertices(s);
    if (pts.empty()) throw std::invalid_argument("the hull of an empty geometry");
    const Delaunay dt(pts);
    // The real triangles, renumbered, with their neighbors among them.
    const auto& all = dt.triangles();
    std::vector<int> id(all.size(), -1);
    std::vector<int> keep;
    for (size_t t = 0; t < all.size(); ++t)
        if (all[t].alive && !dt.isSuper(all[t].v[0]) && !dt.isSuper(all[t].v[1]) && !dt.isSuper(all[t].v[2])) {
            id[t] = int(keep.size());
            keep.push_back(int(t));
        }
    if (keep.empty()) return convexHull(s);  // collinear points
    const auto& pts2 = dt.points();
    struct T {
        int v[3], n[3];
        bool removed = false;
    };
    std::vector<T> tris(keep.size());
    double lo = std::numeric_limits<double>::infinity(), hi = 0;
    auto edgeLen = [&](const T& t, int k) { return std::hypot(pts2[size_t(t.v[(k + 1) % 3])].x - pts2[size_t(t.v[(k + 2) % 3])].x,
                                                               pts2[size_t(t.v[(k + 1) % 3])].y - pts2[size_t(t.v[(k + 2) % 3])].y); };
    for (size_t i = 0; i < keep.size(); ++i) {
        const auto& src = all[size_t(keep[i])];
        for (int k = 0; k < 3; ++k) {
            tris[i].v[k] = src.v[k];
            tris[i].n[k] = src.n[k] >= 0 ? id[size_t(src.n[k])] : -1;
        }
        for (int k = 0; k < 3; ++k) {
            const double len = edgeLen(tris[i], k);
            lo = std::min(lo, len);
            hi = std::max(hi, len);
        }
    }
    // The super-triangle method can leave the triangulation short of the convex hull: a few
    // boundary triangles end up attached to the super vertices and go with them. Walking the
    // boundary (counter-clockwise), fill each inward turn with the triangle across it; the
    // pockets hold no points, so this only restores what's missing.
    {
        std::unordered_map<int, std::pair<int, int>> next;  // a -> (b, triangle) for border edge a->b
        for (size_t i = 0; i < tris.size(); ++i)
            for (int k = 0; k < 3; ++k)
                if (tris[i].n[k] < 0) next[tris[i].v[(k + 1) % 3]] = {tris[i].v[(k + 2) % 3], int(i)};
        auto edgeIndex = [&](const T& t, int a, int b) {
            for (int k = 0; k < 3; ++k)
                if (t.v[(k + 1) % 3] == a && t.v[(k + 2) % 3] == b) return k;
            return -1;
        };
        bool changed = true;
        for (size_t guard = 0; changed && guard < 4 * pts2.size(); ++guard) {
            changed = false;
            for (auto it = next.begin(); it != next.end(); ++it) {
                const int a = it->first, b = it->second.first;
                const auto nb = next.find(b);
                if (nb == next.end()) continue;
                const int c = nb->second.first;
                if (c == a || cross(pts2[size_t(a)], pts2[size_t(b)], pts2[size_t(c)]) >= 0) continue;  // convex or straight
                // A reflex turn at b: add triangle (a, c, b), counter-clockwise.
                const int ta = it->second.second, tb = nb->second.second;
                T t;
                t.v[0] = a;
                t.v[1] = c;
                t.v[2] = b;
                t.n[0] = tb;  // across (c, b)
                t.n[1] = ta;  // across (b, a)
                t.n[2] = -1;  // across (a, c): the new border
                const int fresh = int(tris.size());
                tris[size_t(ta)].n[edgeIndex(tris[size_t(ta)], a, b)] = fresh;
                tris[size_t(tb)].n[edgeIndex(tris[size_t(tb)], b, c)] = fresh;
                tris.push_back(t);
                next.erase(b);
                next[a] = {c, fresh};
                changed = true;
                break;
            }
        }
    }

    // At ratio 1 exactly the longest edge: lo + (hi - lo) can round just below hi, and then the
    // longest edge's triangle would go.
    const double threshold = ratio >= 1 ? hi : lo + ratio * (hi - lo);
    // How many border edges touch each vertex: a vertex on the border can't become a pinch.
    std::vector<int> borderDegree(pts2.size(), 0);
    auto isBorder = [&](const T& t, int k) { return t.n[k] < 0 || tris[size_t(t.n[k])].removed; };
    for (const T& t : tris)
        for (int k = 0; k < 3; ++k)
            if (isBorder(t, k)) {
                ++borderDegree[size_t(t.v[(k + 1) % 3])];
                ++borderDegree[size_t(t.v[(k + 2) % 3])];
            }
    auto longestBorder = [&](const T& t) {
        double best = -1;
        for (int k = 0; k < 3; ++k)
            if (isBorder(t, k)) best = std::max(best, edgeLen(t, k));
        return best;
    };
    std::priority_queue<std::pair<double, int>> queue;
    for (size_t i = 0; i < tris.size(); ++i)
        if (const double l = longestBorder(tris[i]); l >= 0) queue.push({l, int(i)});
    size_t remaining = tris.size();
    while (!queue.empty()) {
        const auto [len, i] = queue.top();
        queue.pop();
        T& t = tris[size_t(i)];
        if (t.removed || len <= threshold || remaining <= 1) continue;
        if (longestBorder(t) != len) continue;  // stale
        int borders = 0, only = -1;
        for (int k = 0; k < 3; ++k)
            if (isBorder(t, k)) {
                ++borders;
                only = k;
            }
        // Only a triangle with one border edge, whose opposite vertex isn't on the border yet:
        // removing it keeps every vertex in the hull and the hull in one piece (as GEOS).
        if (borders != 1 || borderDegree[size_t(t.v[only])] > 0) continue;
        // Remove it: its border edges go, its other edges become border.
        for (int k = 0; k < 3; ++k) {
            const int a = t.v[(k + 1) % 3], b = t.v[(k + 2) % 3];
            const int delta = isBorder(t, k) ? -1 : 1;
            borderDegree[size_t(a)] += delta;
            borderDegree[size_t(b)] += delta;
        }
        t.removed = true;
        --remaining;
        for (int k = 0; k < 3; ++k)
            if (t.n[k] >= 0 && !tris[size_t(t.n[k])].removed)
                queue.push({longestBorder(tris[size_t(t.n[k])]), t.n[k]});
    }
    // The hull is the remaining triangles' border: erosion never pinches the region, so it's
    // one simple cycle. Walk it edge to edge (rather than merging the triangles, which can
    // leave near-collinear vertices touching).
    std::unordered_map<int, int> after;  // a -> b for each border edge a->b
    for (const T& t : tris) {
        if (t.removed) continue;
        for (int k = 0; k < 3; ++k)
            if (isBorder(t, k)) after[t.v[(k + 1) % 3]] = t.v[(k + 2) % 3];
    }
    if (after.empty()) return convexHull(s);
    Ring ring;
    const int first = after.begin()->first;
    int at = first;
    for (size_t steps = 0; steps <= after.size(); ++steps) {
        ring.push_back(pts2[size_t(at)]);
        const auto it = after.find(at);
        if (it == after.end()) break;
        at = it->second;
        if (at == first) break;
    }
    ring.push_back(ring.front());
    return ring;
}

Validity validity(const MultiPolygon& areas) {
    std::vector<std::vector<C::Path64>> polys;
    for (const Polygon& poly : areas) {
        std::vector<C::Path64> rings;
        for (const Ring& r : poly) {
            C::Path64 path = ringPath(r);
            C::Path64 distinct;  // the first 3 different points, if there are 3
            for (size_t i = 0; i < path.size() && distinct.size() < 3; ++i)
                if (std::find(distinct.begin(), distinct.end(), path[i]) == distinct.end()) distinct.push_back(path[i]);
            if (path.size() < 3 || distinct.size() < 3) return invalid("Too few points", path.empty() ? P{} : path.front());
            rings.push_back(std::move(path));
        }
        polys.push_back(std::move(rings));
    }
    // Every ring's segments, for crossings within a ring and between rings.
    std::vector<RingSeg> segs;
    std::vector<size_t> ringSize, ringPoly;
    for (size_t pi = 0; pi < polys.size(); ++pi)
        for (const C::Path64& ring : polys[pi]) {
            const size_t r = ringSize.size();
            ringSize.push_back(ring.size());
            ringPoly.push_back(pi);
            for (size_t i = 0; i < ring.size(); ++i) {
                const P& a = ring[i];
                const P& b = ring[(i + 1) % ring.size()];
                segs.push_back({a, b, r, i});
            }
        }
    std::optional<Validity> found;
    // Segments that meet share a cell of the grid (edgeCells); pairs sharing several are
    // tested in each.
    const auto test = [&](const RingSeg& s, const RingSeg& t) {
        if (s.ring == t.ring) {
            const size_t n = ringSize[s.ring];
            const bool adjacent = (s.index + 1) % n == t.index || (t.index + 1) % n == s.index;
            if (adjacent) {
                // Neighbors share a vertex; they may not fold back over each other (a spike).
                if (crossesOrOverlaps(s.a, s.b, t.a, t.b)) found = invalid("Ring self-intersection", s.b == t.a ? s.b : t.b);
            } else if (segmentsIntersect(s.a, s.b, t.a, t.b)) {
                found = invalid("Ring self-intersection", onSegment(s.a, t.a, t.b) ? s.a : onSegment(s.b, t.a, t.b) ? s.b : t.a);
            }
        } else if (crossesOrOverlaps(s.a, s.b, t.a, t.b)) {
            found = invalid("Self-intersection", s.a);
        }
        return found.has_value();
    };
    if (uint64_t(segs.size()) >= (uint64_t(1) << 32)) throw std::length_error("too many points to check");
    edgeCells(
        segs.size(), [&](size_t i) { return std::pair<const P&, const P&>(segs[i].a, segs[i].b); },
        [&](const std::vector<uint32_t>& edges, const auto&) {
            for (size_t x = 0; x < edges.size() && !found; ++x)
                for (size_t y = x + 1; y < edges.size() && !found; ++y) test(segs[edges[x]], segs[edges[y]]);
        });
    if (found) return *found;
    // Holes inside their shell and not inside each other; shells not inside other parts. A ring
    // inside another lies in its bounding box, so only those are tested; shells, which may be
    // long, are tested through a RingLocator.
    struct Box {
        int64_t x0, y0, x1, y1;
        bool holds(const Box& o) const { return x0 <= o.x0 && y0 <= o.y0 && o.x1 <= x1 && o.y1 <= y1; }
    };
    const auto boxOf = [](const C::Path64& r) {
        Box b{r[0].x, r[0].y, r[0].x, r[0].y};
        for (const P& p : r) b = {std::min(b.x0, p.x), std::min(b.y0, p.y), std::max(b.x1, p.x), std::max(b.y1, p.y)};
        return b;
    };
    std::vector<Box> shellBox;
    std::vector<RingLocator> shells;
    shells.reserve(polys.size());
    for (const auto& rings : polys) {
        shellBox.push_back(boxOf(rings[0]));
        shells.emplace_back(rings[0]);
    }
    // A vertex of `inner` that isn't on the shell `s`, or its first vertex.
    const auto offShell = [&](const C::Path64& inner, size_t s) {
        for (const P& p : inner)
            if (shells[s].side(p) != 1) return p;
        return inner.front();
    };
    for (size_t pi = 0; pi < polys.size(); ++pi) {
        const auto& rings = polys[pi];
        std::vector<Box> holeBox;
        for (size_t h = 1; h < rings.size(); ++h) holeBox.push_back(boxOf(rings[h]));
        for (size_t h = 1; h < rings.size(); ++h) {
            const P p = offShell(rings[h], pi);
            if (shells[pi].side(p) == 0) return invalid("Hole lies outside shell", p);
            for (size_t g = 1; g < rings.size(); ++g)
                if (g != h && holeBox[g - 1].holds(holeBox[h - 1]) && inRing(offBoundaryVertex(rings[h], rings[g]), rings[g]) == 2)
                    return invalid("Nested holes", rings[h].front());
        }
        for (size_t qi = 0; qi < polys.size(); ++qi) {
            if (qi == pi || !shellBox[qi].holds(shellBox[pi])) continue;
            const P p = offShell(rings[0], qi);
            if (shells[qi].side(p) != 2) continue;
            bool inHole = false;
            for (size_t h = 1; h < polys[qi].size() && !inHole; ++h) inHole = inRing(p, polys[qi][h]) != 0;
            if (!inHole) return invalid("Nested shells", p);
        }
    }
    return {};
}

MultiPolygon makeValid(const MultiPolygon& areas) { return unite({areas}); }

namespace {

void requireLimit(double v, const char* what) {
    if (std::isnan(v) || v < 0) throw std::invalid_argument(std::string(what) + " must be a number, 0 or more");
}

}  // namespace

MultiPolygon fillHoles(const MultiPolygon& areas, double maxArea, const Units& units) {
    requireLimit(maxArea, "the largest hole to fill");
    MultiPolygon v = makeValid(areas);
    bool filled = false;
    for (Polygon& p : v) {
        if (p.size() < 2) continue;
        Polygon kept{p[0]};
        for (size_t i = 1; i < p.size(); ++i) {
            if (area({{p[i]}}, units) <= maxArea) filled = true;
            else kept.push_back(std::move(p[i]));
        }
        p = std::move(kept);
    }
    // An island in a filled hole now overlaps its surroundings.
    return filled ? unite({v}) : v;
}

MultiPolygon removeSmallPieces(const MultiPolygon& areas, double minArea, const Units& units) {
    requireLimit(minArea, "the smallest piece to keep");
    MultiPolygon v = makeValid(areas);
    v.erase(std::remove_if(v.begin(), v.end(), [&](const Polygon& p) { return area({p}, units) < minArea; }), v.end());
    return v;
}

Shape affineTransform(const Shape& s, const Affine& m) {
    auto f = [&](const Point& p) { return Point{m.a * p.x + m.b * p.y + m.xoff, m.d * p.x + m.e * p.y + m.yoff}; };
    Shape out = s;
    for (Point& p : out.points) p = f(p);
    for (Line& l : out.lines)
        for (Point& p : l) p = f(p);
    for (Polygon& poly : out.areas)
        for (Ring& r : poly)
            for (Point& p : r) p = f(p);
    return out;
}

}  // namespace wsiannotations::geometry
