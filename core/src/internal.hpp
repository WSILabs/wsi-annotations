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

// A polygon with holes as one open ring, each hole joined to the outline by a cut walked in
// and back out (COCO's polygons have no holes). Fills the same under even-odd and nonzero.
geometry::Ring keyhole(const geometry::Polygon& poly);

}  // namespace wsiannotations::detail
