// A small DICOM Part 10 parser (dicom.hpp). PS3.5 sections 7 (data elements), 7.5 (nesting)
// and 10 (transfer syntaxes); PS3.10 7.1 (the file meta information).
#include "dicom.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "internal.hpp"
#include "wsiannotations/json.hpp"

namespace wsiannotations::dicom {

namespace {

constexpr uint32_t kItem = 0xFFFEE000, kItemEnd = 0xFFFEE00D, kSequenceEnd = 0xFFFEE0DD;
constexpr uint32_t kUndefined = 0xFFFFFFFF;
constexpr int kMaxDepth = 32;

// VRs of the elements the readers use, for implicit VR files (PS3.6).
struct DictEntry {
    uint32_t tag;
    const char* vr;
    const char* keyword;
};
const DictEntry kDictionary[] = {
    {tag(0x0008, 0x0008), "CS", "ImageType"},
    {tag(0x0008, 0x0020), "DA", "StudyDate"},
    {tag(0x0008, 0x0030), "TM", "StudyTime"},
    {tag(0x0008, 0x0050), "SH", "AccessionNumber"},
    {tag(0x0008, 0x0090), "PN", "ReferringPhysicianName"},
    {tag(0x0008, 0x0119), "UC", "LongCodeValue"},
    {tag(0x0008, 0x1030), "LO", "StudyDescription"},
    {tag(0x0010, 0x0030), "DA", "PatientBirthDate"},
    {tag(0x0010, 0x0040), "CS", "PatientSex"},
    {tag(0x0018, 0x1000), "LO", "DeviceSerialNumber"},
    {tag(0x0048, 0x0006), "UL", "TotalPixelMatrixColumns"},
    {tag(0x0048, 0x0007), "UL", "TotalPixelMatrixRows"},
    {tag(0x0008, 0x0005), "CS", "SpecificCharacterSet"},
    {tag(0x0008, 0x0016), "UI", "SOPClassUID"},
    {tag(0x0008, 0x0018), "UI", "SOPInstanceUID"},
    {tag(0x0008, 0x0023), "DA", "ContentDate"},
    {tag(0x0008, 0x0033), "TM", "ContentTime"},
    {tag(0x0008, 0x0060), "CS", "Modality"},
    {tag(0x0008, 0x0070), "LO", "Manufacturer"},
    {tag(0x0008, 0x0100), "SH", "CodeValue"},
    {tag(0x0008, 0x0102), "SH", "CodingSchemeDesignator"},
    {tag(0x0008, 0x0103), "SH", "CodingSchemeVersion"},
    {tag(0x0008, 0x0104), "LO", "CodeMeaning"},
    {tag(0x0008, 0x0120), "UR", "URNCodeValue"},
    {tag(0x0008, 0x0121), "SQ", "EquivalentCodeSequence"},
    {tag(0x0008, 0x103E), "LO", "SeriesDescription"},
    {tag(0x0008, 0x1090), "LO", "ManufacturerModelName"},
    {tag(0x0008, 0x1115), "SQ", "ReferencedSeriesSequence"},
    {tag(0x0008, 0x1140), "SQ", "ReferencedImageSequence"},
    {tag(0x0008, 0x114A), "SQ", "ReferencedInstanceSequence"},
    {tag(0x0008, 0x1150), "UI", "ReferencedSOPClassUID"},
    {tag(0x0008, 0x1155), "UI", "ReferencedSOPInstanceUID"},
    {tag(0x0008, 0x1160), "IS", "ReferencedFrameNumber"},
    {tag(0x0010, 0x0010), "PN", "PatientName"},
    {tag(0x0010, 0x0020), "LO", "PatientID"},
    {tag(0x0018, 0x1020), "LO", "SoftwareVersions"},
    {tag(0x0020, 0x000D), "UI", "StudyInstanceUID"},
    {tag(0x0020, 0x000E), "UI", "SeriesInstanceUID"},
    {tag(0x0020, 0x0010), "SH", "StudyID"},
    {tag(0x0020, 0x0011), "IS", "SeriesNumber"},
    {tag(0x0020, 0x0013), "IS", "InstanceNumber"},
    {tag(0x0024, 0x0202), "LO", "AlgorithmSource"},
    {tag(0x0040, 0x0512), "LO", "ContainerIdentifier"},
    {tag(0x0040, 0x08EA), "SQ", "MeasurementUnitsCodeSequence"},
    {tag(0x0040, 0xA043), "SQ", "ConceptNameCodeSequence"},
    {tag(0x0040, 0xA180), "US", "AnnotationGroupNumber"},
    {tag(0x0048, 0x0301), "CS", "PixelOriginInterpretation"},
    {tag(0x0062, 0x000D), "US", "RecommendedDisplayCIELabValue"},
    {tag(0x0066, 0x0016), "OF", "PointCoordinatesData"},
    {tag(0x0066, 0x0022), "OD", "DoublePointCoordinatesData"},
    {tag(0x0066, 0x002F), "SQ", "AlgorithmFamilyCodeSequence"},
    {tag(0x0066, 0x0031), "LO", "AlgorithmVersion"},
    {tag(0x0066, 0x0032), "LT", "AlgorithmParameters"},
    {tag(0x0066, 0x0036), "LO", "AlgorithmName"},
    {tag(0x0066, 0x0040), "OL", "LongPrimitivePointIndexList"},
    {tag(0x0066, 0x0121), "SQ", "MeasurementsSequence"},
    {tag(0x0066, 0x0125), "OF", "FloatingPointValues"},
    {tag(0x0066, 0x0132), "SQ", "MeasurementValuesSequence"},
    {tag(0x006A, 0x0001), "CS", "AnnotationCoordinateType"},
    {tag(0x006A, 0x0002), "SQ", "AnnotationGroupSequence"},
    {tag(0x006A, 0x0003), "UI", "AnnotationGroupUID"},
    {tag(0x006A, 0x0005), "LO", "AnnotationGroupLabel"},
    {tag(0x006A, 0x0006), "UT", "AnnotationGroupDescription"},
    {tag(0x006A, 0x0007), "CS", "AnnotationGroupGenerationType"},
    {tag(0x006A, 0x0008), "SQ", "AnnotationGroupAlgorithmIdentificationSequence"},
    {tag(0x006A, 0x0009), "SQ", "AnnotationPropertyCategoryCodeSequence"},
    {tag(0x006A, 0x000A), "SQ", "AnnotationPropertyTypeCodeSequence"},
    {tag(0x006A, 0x000B), "SQ", "AnnotationPropertyTypeModifierCodeSequence"},
    {tag(0x006A, 0x000C), "UL", "NumberOfAnnotations"},
    {tag(0x006A, 0x000D), "CS", "AnnotationAppliesToAllOpticalPaths"},
    {tag(0x006A, 0x000E), "SH", "ReferencedOpticalPathIdentifier"},
    {tag(0x006A, 0x000F), "CS", "AnnotationAppliesToAllZPlanes"},
    {tag(0x006A, 0x0010), "FD", "CommonZCoordinateValue"},
    {tag(0x006A, 0x0011), "OL", "AnnotationIndexList"},
    {tag(0x0070, 0x0023), "CS", "GraphicType"},
    {tag(0x0070, 0x0080), "CS", "ContentLabel"},
    {tag(0x0070, 0x0081), "LO", "ContentDescription"},
    {tag(0x0070, 0x0084), "PN", "ContentCreatorName"},
};

const char* dictionaryVr(uint32_t t) {
    for (const DictEntry& e : kDictionary)
        if (e.tag == t) return e.vr;
    return "UN";
}

// VRs with a 2-byte reserved field and a 4-byte length in explicit VR (PS3.5 7.1.2).
bool longVr(const char* vr) {
    for (const char* v : {"OB", "OD", "OF", "OL", "OV", "OW", "SQ", "SV", "UC", "UN", "UR", "UT", "UV"})
        if (std::strcmp(vr, v) == 0) return true;
    return false;
}

[[noreturn]] void fail(const std::string& what, size_t at) {
    throw ReadError("DICOM: " + what + " at byte " + std::to_string(at), "parse");
}

class Parser {
public:
    explicit Parser(std::string_view b, bool headerOnly = false) : b_(b), headerOnly_(headerOnly) {}

    uint16_t u16(size_t at) const {
        return uint16_t(uint8_t(b_[at]) | uint8_t(b_[at + 1]) << 8);
    }
    uint32_t u32(size_t at) const {
        return uint32_t(uint8_t(b_[at])) | uint32_t(uint8_t(b_[at + 1])) << 8 | uint32_t(uint8_t(b_[at + 2])) << 16 |
               uint32_t(uint8_t(b_[at + 3])) << 24;
    }
    uint32_t tagAt(size_t at) const { return uint32_t(u16(at)) << 16 | u16(at + 2); }

    // One element at pos (not an item or a delimiter); returns the position after it.
    size_t element(size_t pos, size_t end, bool implicit, int depth, Element* e) {
        if (end - pos < 8) fail("truncated element", pos);
        e->tag = tagAt(pos);
        uint32_t len;
        size_t start;
        if (implicit) {
            std::memcpy(e->vr, dictionaryVr(e->tag), 3);
            len = u32(pos + 4);
            start = pos + 8;
        } else {
            e->vr[0] = b_[pos + 4];
            e->vr[1] = b_[pos + 5];
            e->vr[2] = 0;
            if (e->vr[0] < 'A' || e->vr[0] > 'Z' || e->vr[1] < 'A' || e->vr[1] > 'Z')
                fail("element " + tagText(e->tag) + " has no VR (implicit VR in an explicit VR file?)", pos);
            if (longVr(e->vr)) {
                if (end - pos < 12) fail("truncated element", pos);
                len = u32(pos + 8);
                start = pos + 12;
            } else {
                len = u16(pos + 6);
                start = pos + 8;
            }
        }
        const bool sq = std::strcmp(e->vr, "SQ") == 0;
        if (len == kUndefined) {
            if (sq || std::strcmp(e->vr, "UN") == 0) {
                // An undefined-length UN is a sequence in implicit VR (PS3.5 6.2.2).
                e->sequence = true;
                std::memcpy(e->vr, "SQ", 3);
                return items(start, end, implicit || !sq, depth, kUndefined, e);
            }
            if (std::strcmp(e->vr, "OB") == 0 || std::strcmp(e->vr, "OW") == 0) return encapsulated(start, end);
            fail("element " + tagText(e->tag) + " (" + e->vr + ") has an undefined length", pos);
        }
        if (len > end - start) fail("element " + tagText(e->tag) + " runs past its end", pos);
        if (sq) {
            e->sequence = true;
            items(start, start + len, implicit, depth, len, e);
            return start + len;
        }
        e->value = b_.substr(start, len);
        return start + len;
    }

    // A sequence's items, from pos; `len` is the sequence's length or kUndefined.
    size_t items(size_t pos, size_t end, bool implicit, int depth, uint32_t len, Element* e) {
        if (depth >= kMaxDepth) fail("sequences nested too deeply", pos);
        for (;;) {
            if (len != kUndefined && pos == end) return pos;
            if (end - pos < 8) fail("sequence " + tagText(e->tag) + " has no end", pos);
            const uint32_t t = tagAt(pos);
            const uint32_t ilen = u32(pos + 4);
            if (t == kSequenceEnd) {
                if (len != kUndefined) fail("sequence delimiter in a defined-length sequence", pos);
                return pos + 8;
            }
            if (t != kItem) fail("expected an item in sequence " + tagText(e->tag), pos);
            pos += 8;
            e->items.emplace_back();
            if (ilen == kUndefined) {
                pos = dataset(pos, end, implicit, depth + 1, true, &e->items.back());
            } else {
                if (ilen > end - pos) fail("item runs past its end", pos);
                dataset(pos, pos + ilen, implicit, depth + 1, false, &e->items.back());
                pos += ilen;
            }
        }
    }

    // Elements from pos to end, or (delimited) to an item delimiter; returns the position after.
    size_t dataset(size_t pos, size_t end, bool implicit, int depth, bool delimited, Dataset* out) {
        while (pos < end) {
            if (end - pos < 8) fail("truncated element", pos);
            const uint32_t t = tagAt(pos);
            if (t == kItemEnd) {
                if (!delimited) fail("item delimiter in a defined-length item", pos);
                return pos + 8;
            }
            if (t == kItem || t == kSequenceEnd) fail("item or sequence delimiter out of place", pos);
            if (headerOnly_ && depth == 0 && t >= tag(0x7FE0, 0x0010)) return end;  // the pixel data: stop
            out->emplace_back();
            pos = element(pos, end, implicit, depth, &out->back());
        }
        if (delimited) fail("item has no end", pos);
        return pos;
    }

    // Encapsulated pixel data: items up to the sequence delimiter, skipped.
    size_t encapsulated(size_t pos, size_t end) {
        for (;;) {
            if (end - pos < 8) fail("encapsulated data has no end", pos);
            const uint32_t t = tagAt(pos), ilen = u32(pos + 4);
            if (t == kSequenceEnd) return pos + 8;
            if (t != kItem || ilen > end - pos - 8) fail("bad encapsulated item", pos);
            pos += 8 + ilen;
        }
    }

private:
    std::string_view b_;
    bool headerOnly_ = false;
};

}  // namespace

const char* keyword(uint32_t t) {
    for (const DictEntry& e : kDictionary)
        if (e.tag == t) return e.keyword;
    return nullptr;
}

bool isPart10(std::string_view bytes) { return bytes.size() >= 132 && bytes.substr(128, 4) == "DICM"; }

File parse(std::string_view bytes, bool headerOnly) {
    if (!isPart10(bytes)) throw ReadError("not a DICOM file: no DICM after the 128-byte preamble", "not-a-document");
    Parser p(bytes, headerOnly);
    File f;
    size_t pos = 132;
    while (bytes.size() - pos >= 2 && p.u16(pos) == 0x0002) {
        f.meta.emplace_back();
        pos = p.element(pos, bytes.size(), false, 0, &f.meta.back());
    }
    f.transferSyntax = text(find(f.meta, tag(0x0002, 0x0010)), false);
    if (f.transferSyntax == "1.2.840.10008.1.2.1.99")
        throw ReadError("deflated DICOM (transfer syntax " + f.transferSyntax + ") isn't read yet", "unsupported");
    if (f.transferSyntax == "1.2.840.10008.1.2.2")
        throw ReadError("big endian DICOM (transfer syntax " + f.transferSyntax + ", retired) isn't read", "unsupported");
    f.implicitVr = f.transferSyntax == "1.2.840.10008.1.2";
    p.dataset(pos, bytes.size(), f.implicitVr, 0, false, &f.data);
    return f;
}

bool lookup(std::string_view keyword, uint32_t* t, const char** vr) {
    for (const DictEntry& e : kDictionary)
        if (keyword == e.keyword) {
            *t = e.tag;
            *vr = e.vr;
            return true;
        }
    return false;
}

namespace {

void put16(std::string* s, uint16_t v) {
    *s += char(v & 0xFF);
    *s += char(v >> 8);
}
void put32(std::string* s, uint32_t v) {
    for (int k = 0; k < 4; ++k) *s += char((v >> (8 * k)) & 0xFF);
}

std::string encode(OutSet set);

// One element, explicit VR little endian; strings padded to even length (UI with NUL).
std::string encodeElement(const Out& e) {
    std::string value;
    if (e.vr == "SQ") {
        for (const OutSet& item : e.items) {
            const std::string body = encode(item);
            put16(&value, 0xFFFE);
            put16(&value, 0xE000);
            put32(&value, uint32_t(body.size()));
            value += body;
        }
    } else {
        value = e.bytes;
        if (value.size() % 2) value += e.vr == "UI" || e.vr == "OB" || e.vr == "UN" ? '\0' : ' ';
    }
    std::string out;
    put16(&out, uint16_t(e.tag >> 16));
    put16(&out, uint16_t(e.tag & 0xFFFF));
    out += e.vr;
    if (longVr(e.vr.c_str())) {
        put16(&out, 0);
        put32(&out, uint32_t(value.size()));
    } else {
        if (value.size() > 0xFFFF) throw ReadError("DICOM: a " + e.vr + " value too long to write", "write");
        put16(&out, uint16_t(value.size()));
    }
    return out + value;
}

std::string encode(OutSet set) {
    std::stable_sort(set.begin(), set.end(), [](const Out& a, const Out& b) { return a.tag < b.tag; });
    std::string out;
    for (const Out& e : set) out += encodeElement(e);
    return out;
}

}  // namespace

std::string write(OutSet meta, OutSet data) {
    // The meta group's length element first, counting the rest of the group.
    meta.erase(std::remove_if(meta.begin(), meta.end(), [](const Out& e) { return e.tag == tag(0x0002, 0x0000); }),
               meta.end());
    const std::string body = encode(meta);
    std::string length;
    put32(&length, uint32_t(body.size()));
    std::string out(128, '\0');
    out += "DICM";
    out += encodeElement(Out{tag(0x0002, 0x0000), "UL", length, {}});
    out += body;
    out += encode(std::move(data));
    return out;
}

const Element* find(const Dataset& d, uint32_t t) {
    for (const Element& e : d)
        if (e.tag == t) return &e;
    return nullptr;
}

std::string text(const Element* e, bool utf8) {
    if (!e) return "";
    std::string_view v = e->value;
    while (!v.empty() && (v.back() == ' ' || v.back() == '\0')) v.remove_suffix(1);
    std::string out;
    out.reserve(v.size());
    for (size_t i = 0; i < v.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(v[i]);
        if (c < 0x80) {
            out += char(c);
        } else if (!utf8) {  // Latin-1 to UTF-8
            out += char(0xC0 | c >> 6);
            out += char(0x80 | (c & 0x3F));
        } else {
            // A valid UTF-8 sequence is copied; any other byte becomes U+FFFD.
            const size_t n = c >= 0xF0 && c <= 0xF4 ? 4 : c >= 0xE0 ? 3 : c >= 0xC2 && c <= 0xDF ? 2 : 0;
            bool ok = n > 0 && i + n <= v.size();
            for (size_t k = 1; ok && k < n; ++k) ok = (static_cast<unsigned char>(v[i + k]) & 0xC0) == 0x80;
            if (ok) {
                out.append(v.substr(i, n));
                i += n - 1;
            } else {
                out += "\xEF\xBF\xBD";
            }
        }
    }
    return out;
}

std::vector<double> numbers(const Element* e) {
    std::vector<double> out;
    if (!e) return out;
    const std::string vr = e->vr;
    size_t w = 0;
    if (vr == "OF" || vr == "FL" || vr == "OL" || vr == "UL" || vr == "SL") w = 4;
    else if (vr == "OD" || vr == "FD" || vr == "OV" || vr == "UV" || vr == "SV") w = 8;
    else if (vr == "OW" || vr == "US" || vr == "SS") w = 2;
    if (!w) return out;
    const std::string_view b = e->value;
    out.reserve(b.size() / w);
    for (size_t at = 0; at + w <= b.size(); at += w) {
        uint64_t bits = 0;
        for (size_t k = 0; k < w; ++k) bits |= uint64_t(uint8_t(b[at + k])) << (8 * k);
        if (vr == "OF" || vr == "FL") {
            float x;
            const uint32_t b32 = uint32_t(bits);
            std::memcpy(&x, &b32, 4);
            // As the shortest decimal that reads back as the same float: 20.4, not 20.3999996.
            // Read as a double and narrowed, which for these texts of at most 9 digits is
            // the float strtof would read (test_numbers.cpp checks).
            double d = x;
            if (std::isfinite(x)) {
                for (int p = 6; p <= 9; ++p) {
                    const std::string text = detail::cFormatG(double(x), p);
                    const double read = detail::cStrtod(text.c_str(), nullptr);
                    if (float(read) == x) {
                        d = read;
                        break;
                    }
                }
            }
            out.push_back(d);
        } else if (vr == "OD" || vr == "FD") {
            double x;
            std::memcpy(&x, &bits, 8);
            out.push_back(x);
        } else if (vr == "SS") {
            out.push_back(int16_t(uint16_t(bits)));
        } else if (vr == "SL") {
            out.push_back(int32_t(uint32_t(bits)));
        } else if (vr == "SV") {
            out.push_back(double(int64_t(bits)));
        } else {
            out.push_back(double(bits));
        }
    }
    return out;
}

bool isStringVr(const char* vr) {
    for (const char* v : {"AE", "AS", "CS", "DA", "DS", "DT", "IS", "LO", "LT", "PN", "SH", "ST", "TM", "UC", "UI", "UR", "UT"})
        if (std::strcmp(vr, v) == 0) return true;
    return false;
}

bool isNumberVr(const char* vr) {
    for (const char* v : {"FL", "FD", "OF", "OD", "OL", "OV", "OW", "SL", "SS", "SV", "UL", "US", "UV"})
        if (std::strcmp(vr, v) == 0) return true;
    return false;
}

std::string tagText(uint32_t t) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%04X,%04X", unsigned(t >> 16), unsigned(t & 0xFFFF));
    return buf;
}

}  // namespace wsiannotations::dicom
