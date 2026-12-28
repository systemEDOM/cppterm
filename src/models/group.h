#pragma once
#include <cstdint>
#include <string>

struct Group {
    std::string id, name;
    int sort_order = 0;
    int64_t created_at = 0, updated_at = 0;
};
