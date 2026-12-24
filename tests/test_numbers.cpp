// Numbers in the C locale (internal.hpp, c_locale.cpp).
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

#include "doctest.h"
#include "internal.hpp"

using namespace wsiannotations;

// dicom.cpp reads a float's shortest text (6 to 9 digits) as float(cStrtod(...)), there being
// no strtof in the C locale on every Windows runtime. Going through double could in principle
// round differently from strtof, so check it doesn't, on floats across the range.
TEST_CASE("a short decimal read as a double and narrowed is the float strtof reads") {
    std::mt19937 rng(20261224);
    int checked = 0;
    for (int i = 0; i < 200000; ++i) {
        uint32_t bits = rng();
        float x;
        std::memcpy(&x, &bits, 4);
        if (!std::isfinite(x)) continue;
        for (int p = 6; p <= 9; ++p) {
            const std::string text = detail::cFormatG(double(x), p);
            REQUIRE(!text.empty());
            const float viaDouble = float(detail::cStrtod(text.c_str(), nullptr));
            const float direct = std::strtof(text.c_str(), nullptr);  // the test runs in "C"
            if (std::memcmp(&viaDouble, &direct, 4) != 0) {
                FAIL_CHECK(text << ": " << viaDouble << " through double, " << direct << " by strtof");
            }
            ++checked;
        }
    }
    CHECK(checked > 700000);
    // Halfway between two floats, exactly: both read it ties-to-even.
    CHECK(float(detail::cStrtod("16777217", nullptr)) == 16777216.0f);
    CHECK(float(detail::cStrtod("20.4", nullptr)) == 20.4f);
}
