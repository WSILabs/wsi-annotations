// C++ Clipper2 2.0.1 side of the spike: runs out/cases.txt, prints results.
//
//   harness_cpp <cases.txt> <results.txt>
//
// Output, per case (paths in Clipper's output order; compare.py normalizes):
//   CASE <name>
//   P x y x y ...        a closed result path (flat output and offsets)
//   L x y x y ...        an open result path
//   N <depth> x y ...    a PolyTree node, in pre-order; depth 1 = an outer
//   ERR <text>           the operation failed or threw
//   TIME <ns>            median time of the operation over the case's reps
//   END

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "clipper2/clipper.h"

using namespace Clipper2Lib;

namespace {

struct Case {
    std::string name;
    int reps = 1;
    std::vector<std::string> op;
    Paths64 subjects, opens, clips;
};

ClipType clipType(const std::string& s) {
    if (s == "intersection") return ClipType::Intersection;
    if (s == "union") return ClipType::Union;
    if (s == "difference") return ClipType::Difference;
    if (s == "xor") return ClipType::Xor;
    return ClipType::NoClip;
}

FillRule fillRule(const std::string& s) {
    if (s == "nonzero") return FillRule::NonZero;
    if (s == "positive") return FillRule::Positive;
    if (s == "negative") return FillRule::Negative;
    return FillRule::EvenOdd;
}

JoinType joinType(const std::string& s) {
    if (s == "square") return JoinType::Square;
    if (s == "bevel") return JoinType::Bevel;
    if (s == "round") return JoinType::Round;
    return JoinType::Miter;
}

EndType endType(const std::string& s) {
    if (s == "joined") return EndType::Joined;
    if (s == "butt") return EndType::Butt;
    if (s == "square") return EndType::Square;
    if (s == "round") return EndType::Round;
    return EndType::Polygon;
}

Path64 readPath(std::istringstream& in) {
    Path64 p;
    int64_t x, y;
    while (in >> x >> y) p.emplace_back(x, y);
    return p;
}

void writePath(std::ostream& out, const char* tag, const Path64& p, int depth = -1) {
    out << tag;
    if (depth >= 0) out << ' ' << depth;
    for (const Point64& q : p) out << ' ' << q.x << ' ' << q.y;
    out << '\n';
}

void writeTree(std::ostream& out, const PolyPath64& node, int depth) {
    for (const auto& child : node) {
        writePath(out, "N", child->Polygon(), depth);
        writeTree(out, *child, depth + 1);
    }
}

struct Result {
    Paths64 closed, open;
    PolyTree64 tree;
    bool isTree = false;
    std::string error;
};

void run(const Case& c, Result& r) {
    const std::string& kind = c.op[0];
    if (kind == "bool") {
        Clipper64 clipper;
        if (!c.subjects.empty()) clipper.AddSubject(c.subjects);
        if (!c.opens.empty()) clipper.AddOpenSubject(c.opens);
        if (!c.clips.empty()) clipper.AddClip(c.clips);
        bool ok;
        if (c.op[3] == "tree") {
            r.isTree = true;
            ok = clipper.Execute(clipType(c.op[1]), fillRule(c.op[2]), r.tree, r.open);
        } else {
            ok = clipper.Execute(clipType(c.op[1]), fillRule(c.op[2]), r.closed, r.open);
        }
        if (!ok) r.error = "Execute returned false";
    } else if (kind == "offset") {
        ClipperOffset co(std::stod(c.op[4]), std::stod(c.op[5]));
        // Closed paths are united first, as wsi-annotations and openscope-qt do: Clipper2 offsets
        // each path on its own, and shrinking paths that overlap leaves pieces of the overlap out.
        co.AddPaths(c.op[3] == "polygon" ? Union(c.subjects, FillRule::NonZero) : c.subjects, joinType(c.op[2]), endType(c.op[3]));
        co.AddPaths(c.opens, joinType(c.op[2]), endType(c.op[3]));
        co.Execute(std::stod(c.op[1]), r.closed);
        if (co.ErrorCode()) r.error = "offset error " + std::to_string(co.ErrorCode());
    } else if (kind == "simplify") {
        const bool closed = c.op[2] == "closed";
        r.closed = SimplifyPaths(closed ? c.subjects : c.opens, std::stod(c.op[1]), closed);
        if (!closed) std::swap(r.closed, r.open);
    } else {
        r.error = "unknown op " + kind;
    }
}

void runCase(const Case& c, std::ostream& out) {
    out << "CASE " << c.name << '\n';
    std::vector<long long> times;
    for (int i = 0; i < c.reps; ++i) {
        Result r;  // PolyTree64 can't be copied or moved: print the first run's result here
        const auto t0 = std::chrono::steady_clock::now();
        try {
            run(c, r);
        } catch (const std::exception& e) {
            r.error = std::string("exception: ") + e.what();
        }
        const auto t1 = std::chrono::steady_clock::now();
        times.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        if (i > 0) continue;
        if (!r.error.empty()) {
            out << "ERR " << r.error << '\n';
        } else {
            for (const Path64& p : r.closed) writePath(out, "P", p);
            for (const Path64& p : r.open) writePath(out, "L", p);
            if (r.isTree) writeTree(out, r.tree, 1);
        }
    }
    std::sort(times.begin(), times.end());
    out << "TIME " << times[times.size() / 2] << "\nEND\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: harness_cpp <cases.txt> <results.txt>\n";
        return 2;
    }
    std::ifstream in(argv[1]);
    std::ofstream out(argv[2], std::ios::binary);
    if (!in || !out) {
        std::cerr << "can't open input or output\n";
        return 2;
    }
    std::string line;
    Case c;
    int n = 0;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        std::istringstream ls(line);
        std::string tag;
        ls >> tag;
        if (tag == "CASE") {
            c = Case{};
            ls >> c.name >> c.reps;
            if (!ls || c.reps < 1) {
                std::cerr << "bad CASE line: " << line << '\n';
                return 2;
            }
        } else if (tag == "OP") {
            std::string w;
            while (ls >> w) c.op.push_back(w);
        } else if (tag == "S") {
            c.subjects.push_back(readPath(ls));
        } else if (tag == "O") {
            c.opens.push_back(readPath(ls));
        } else if (tag == "C") {
            c.clips.push_back(readPath(ls));
        } else if (tag == "END") {
            runCase(c, out);
            ++n;
        }
    }
    std::cerr << "cpp: " << n << " cases\n";
    return 0;
}
