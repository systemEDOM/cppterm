#pragma once
#include <cstdint>
#include <string>

struct Snippet {
    std::string id, name, command, description;
    int64_t created_at = 0, updated_at = 0;
};
