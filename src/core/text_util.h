// Small string utilities shared by models, storage, core, app and UI code.
#pragma once
#include <string>
#include <string_view>

namespace cppterm {

// Lowercases ASCII letters A-Z only; all other bytes pass through unchanged.
std::string lowerAscii(std::string s);

// Trims ASCII whitespace (space, \t, \n, \r, \f, \v) from both ends.
std::string trim(const std::string& s);

// Locale-independent ASCII case-insensitive comparisons/substring search.
bool equalsIgnoreCase(std::string_view a, std::string_view b);
int compareIgnoreCase(std::string_view a, std::string_view b);
bool containsIgnoreCase(std::string_view haystack, std::string_view needle);

// Strict base-10 non-negative integer parsing. Optional surrounding whitespace is
// trimmed when trimWs is true; values above maxValue, signs and overflow fail.
bool parseUint(const std::string& raw, int maxValue, int& out, bool trimWs = true);

}  // namespace cppterm
