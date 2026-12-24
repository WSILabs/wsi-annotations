// Helpers the readers (formats.cpp) and writers (writers.cpp) share. Not public API.
#pragma once

#include <string>

#include "wsiannotations/document.hpp"

namespace wsiannotations::detail {

// strtod and snprintf's "%.*g" in the C locale, whatever locale the process has set: an
// app may set one from the environment (Qt does, on Linux and macOS), and in a
// comma-decimal locale the C library writes 20.5 as "20,5" and reads "20.5" as 20. There's
// no strtof: Windows' msvcrt.dll has no _strtof_l, and only recent MinGW runtimes make one
// up, so a float is read as float(cStrtod(...)) (see dicom.cpp).
double cStrtod(const char* s, char** end);
std::string cFormatG(double v, int precision);

// <cctype>'s tests and case changes for ASCII alone, as in the C locale: in a single-byte
// locale such as ISO 8859-1, <cctype> also takes bytes from 0x80 (0xA0 as a space, 0xC3
// lowered to 0xE3), which are pieces of UTF-8 characters here.
inline bool asciiSpace(unsigned char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
inline bool asciiAlpha(unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
inline bool asciiAlnum(unsigned char c) { return asciiAlpha(c) || (c >= '0' && c <= '9'); }
inline char asciiLower(unsigned char c) { return char(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c); }
inline char asciiUpper(unsigned char c) { return char(c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c); }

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
