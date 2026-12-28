#include "core/text_util.h"

namespace cppterm {

namespace {

char asciiLowerChar(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : static_cast<char>(c);
}

bool asciiSpace(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

}  // namespace

std::string lowerAscii(std::string s) {
    for (char& c : s)
        c = asciiLowerChar(static_cast<unsigned char>(c));
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && asciiSpace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && asciiSpace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

bool equalsIgnoreCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (asciiLowerChar(static_cast<unsigned char>(a[i])) != asciiLowerChar(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

int compareIgnoreCase(std::string_view a, std::string_view b) {
    const size_t n = a.size() < b.size() ? a.size() : b.size();
    for (size_t i = 0; i < n; ++i) {
        const unsigned char ca = static_cast<unsigned char>(asciiLowerChar(static_cast<unsigned char>(a[i])));
        const unsigned char cb = static_cast<unsigned char>(asciiLowerChar(static_cast<unsigned char>(b[i])));
        if (ca != cb)
            return ca < cb ? -1 : 1;
    }
    if (a.size() == b.size())
        return 0;
    return a.size() < b.size() ? -1 : 1;
}

bool containsIgnoreCase(std::string_view haystack, std::string_view needle) {
    if (needle.empty())
        return true;
    if (needle.size() > haystack.size())
        return false;
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        size_t j = 0;
        while (j < needle.size() && asciiLowerChar(static_cast<unsigned char>(haystack[i + j])) ==
                                        asciiLowerChar(static_cast<unsigned char>(needle[j])))
            ++j;
        if (j == needle.size())
            return true;
    }
    return false;
}

bool parseUint(const std::string& raw, int maxValue, int& out, bool trimWs) {
    const std::string s = trimWs ? trim(raw) : raw;
    if (s.empty())
        return false;
    int v = 0;
    for (char c : s) {
        if (c < '0' || c > '9')
            return false;
        const int digit = c - '0';
        if (v > (maxValue - digit) / 10)
            return false;
        v = v * 10 + digit;
        if (v > maxValue)
            return false;
    }
    out = v;
    return true;
}

}  // namespace cppterm
