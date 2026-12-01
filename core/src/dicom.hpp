// A small DICOM Part 10 parser: enough for Microscopy Bulk Simple Annotations (formats.md,
// "DICOM"). Explicit and implicit VR little endian; sequences and items of defined and
// undefined length; values kept as views into the caller's bytes. Not a general DICOM
// library: no big endian, no deflate, no pixel data decoding.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace wsiannotations::dicom {

struct Element;
using Dataset = std::vector<Element>;

struct Element {
    uint32_t tag = 0;                // group << 16 | element
    char vr[3] = {'U', 'N', 0};      // as written; in implicit VR, from a small dictionary or "UN"
    std::string_view value;          // the value's bytes (empty for a sequence)
    std::vector<Dataset> items;      // a sequence's items
    bool sequence = false;
};

struct File {
    Dataset meta;                    // group 0002
    Dataset data;
    std::string transferSyntax;
    bool implicitVr = false;
};

constexpr uint32_t tag(uint16_t group, uint16_t element) { return uint32_t(group) << 16 | element; }

// "DICM" after a 128-byte preamble.
bool isPart10(std::string_view bytes);

// Throws ReadError ("not-a-document", "unsupported", "parse") on anything it can't read.
File parse(std::string_view bytes);

const Element* find(const Dataset& d, uint32_t t);

// A string value, trailing spaces and NULs removed, as UTF-8 (utf8: the file's character set
// is ISO_IR 192; otherwise the bytes are taken as Latin-1).
std::string text(const Element* e, bool utf8);

// Numbers of a binary or numeric value, read by its VR (OF/FL 4-byte floats, OD/FD 8-byte,
// OL/UL 4-byte unsigned, OV/UV 8-byte, OW/US 2-byte, SS/SL/SV signed). Empty for others.
std::vector<double> numbers(const Element* e);

// The VR's kind, for writing values generically.
bool isStringVr(const char* vr);
bool isNumberVr(const char* vr);

// The keyword of an element in the parser's dictionary (the elements the readers use), or null.
const char* keyword(uint32_t t);

// "gggg,eeee", upper-case hex.
std::string tagText(uint32_t t);

}  // namespace wsiannotations::dicom
