// Platform device-unlock credential storage (Windows Credential Manager / POSIX 0600 file).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace cppterm {

bool credWrite(const std::string& target, const std::string& userName, const std::vector<uint8_t>& secret);
bool credRead(const std::string& target, std::vector<uint8_t>& out);
bool credDelete(const std::string& target);

}  // namespace cppterm
