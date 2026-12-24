// Helpers the readers (formats.cpp) and writers (writers.cpp) share. Not public API.
#pragma once

#include <string>

#include "wsiannotations/document.hpp"

namespace wsiannotations::detail {

// The model's ellipse (model.md, "Shape hints"): 128 segments from east, clockwise on screen
// (y down), scaled so the polygon's area is the true ellipse's, closed.
geometry::Ring ellipseRing(double cx, double cy, double rx, double ry);

// A ring turned by `rotation` radians about (cx, cy), as large_image turns them (in pixel
// coordinates, y down: positive turns +x toward +y).
geometry::Ring rotated(geometry::Ring r, double cx, double cy, double rotation);

// large_image's color strings (#rgb, #rgba, #rrggbb, #rrggbbaa, rgb(), rgba()); alpha 1 when
// the form has none. False for anything else.
bool dsaColor(const std::string& s, Rgb* rgb, double* alpha);

// The shortest text that reads back as v, as std::to_chars(v) writes it (the plain overload:
// fixed or scientific, whichever is shorter, fixed on a tie) and as
// std::to_chars(v, chars_format::fixed) does (`plainDecimal`: never an exponent).
// Independent of the locale, and of std::to_chars for doubles, which macOS's libc++ has only
// from 13.3 (pip can't tell 13.3 from 13.0, so the wheels mustn't need it).
std::string shortestNumber(double v);
std::string plainDecimal(double v);

// A polygon with holes as one open ring, each hole joined to the outline by a cut walked in
// and back out (COCO's polygons have no holes). Fills the same under even-odd and nonzero.
geometry::Ring keyhole(const geometry::Polygon& poly);

}  // namespace wsiannotations::detail
