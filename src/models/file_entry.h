#pragma once
#include <cstdint>
#include <string>

enum class FileKind { Dir, File, Config, Script, Markdown, Archive, Image, Binary };

struct FileEntry {
    std::string name;
    FileKind kind = FileKind::File;
    uint64_t size = 0;
    std::string modified;
};
