// Numbers in the C locale, whatever locale the process has set (internal.hpp).
#include <clocale>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include "internal.hpp"

#if defined(_WIN32)
#include <locale.h>
#elif !defined(__EMSCRIPTEN__)
#include <locale.h>
#if defined(__APPLE__)
#include <xlocale.h>
#endif
#endif

namespace wsiannotations::detail {

#if defined(_WIN32)

namespace {
_locale_t cLocale() {
    static const _locale_t c = _create_locale(LC_ALL, "C");
    return c;
}
}  // namespace

double cStrtod(const char* s, char** end) { return _strtod_l(s, end, cLocale()); }
float cStrtof(const char* s, char** end) { return _strtof_l(s, end, cLocale()); }

std::string cFormatG(double v, int precision) {
    char buf[64];
    const int n = _snprintf_s_l(buf, sizeof buf, _TRUNCATE, "%.*g", cLocale(), precision, v);
    return n > 0 && n < int(sizeof buf) ? std::string(buf, size_t(n)) : std::string();
}

#elif defined(__EMSCRIPTEN__)

// musl's numbers are always in the C locale.
double cStrtod(const char* s, char** end) { return std::strtod(s, end); }
float cStrtof(const char* s, char** end) { return std::strtof(s, end); }

std::string cFormatG(double v, int precision) {
    char buf[64];
    const int n = std::snprintf(buf, sizeof buf, "%.*g", precision, v);
    return n > 0 && n < int(sizeof buf) ? std::string(buf, size_t(n)) : std::string();
}

#else

namespace {
locale_t cLocale() {
    static const locale_t c = newlocale(LC_ALL_MASK, "C", locale_t(0));
    return c;
}

// This thread in the C locale while it lives; the process's locale is left alone.
class InC {
public:
    InC() : was_(cLocale() ? uselocale(cLocale()) : locale_t(0)) {}
    ~InC() {
        if (was_) uselocale(was_);
    }
    InC(const InC&) = delete;
    InC& operator=(const InC&) = delete;

private:
    locale_t was_;
};
}  // namespace

double cStrtod(const char* s, char** end) {
    InC c;
    return std::strtod(s, end);
}

float cStrtof(const char* s, char** end) {
    InC c;
    return std::strtof(s, end);
}

std::string cFormatG(double v, int precision) {
    InC c;
    char buf[64];
    const int n = std::snprintf(buf, sizeof buf, "%.*g", precision, v);
    return n > 0 && n < int(sizeof buf) ? std::string(buf, size_t(n)) : std::string();
}

#endif

}  // namespace wsiannotations::detail
