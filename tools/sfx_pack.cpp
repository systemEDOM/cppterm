// Archive packer for tools/sfx_stub.cpp (single-file CppTerm launcher).
// Usage: sfx_pack <archive_out> <filelist.tsv>
// filelist.tsv: one file per line, "absolute_source_path<TAB>relative/archive/path" (UTF-8).
// Builds a raw RTPACK02 blob and compresses it as one XZ stream (x86 BCJ + LZMA2) using liblzma.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <lzma.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty())
        return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0)
        return std::wstring();
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

void appendU16(std::vector<uint8_t>& b, uint16_t v) {
    size_t o = b.size();
    b.resize(o + 2);
    std::memcpy(b.data() + o, &v, 2);
}
void appendU32(std::vector<uint8_t>& b, uint32_t v) {
    size_t o = b.size();
    b.resize(o + 4);
    std::memcpy(b.data() + o, &v, 4);
}
void appendU64(std::vector<uint8_t>& b, uint64_t v) {
    size_t o = b.size();
    b.resize(o + 8);
    std::memcpy(b.data() + o, &v, 8);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) {
        std::fwprintf(stderr, L"usage: sfx_pack <archive_out> <filelist.tsv>\n");
        return 2;
    }
    const std::filesystem::path outPath(argv[1]);
    std::ifstream list(std::filesystem::path(argv[2]), std::ios::binary);
    if (!list) {
        std::fwprintf(stderr, L"cannot open file list %ls\n", argv[2]);
        return 1;
    }
    std::string text((std::istreambuf_iterator<char>(list)), std::istreambuf_iterator<char>());
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF)
        text.erase(0, 3);

    std::vector<uint8_t> raw;
    raw.reserve(96u * 1024u * 1024u);
    raw.insert(raw.end(), {'R', 'T', 'P', 'A', 'C', 'K', '0', '2'});
    appendU32(raw, 0);
    uint32_t count = 0;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = (nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? text.size() : nl + 1;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;
        size_t tab = line.find('\t');
        if (tab == std::string::npos) {
            std::fwprintf(stderr, L"bad line in list\n");
            return 1;
        }
        std::string srcUtf8 = line.substr(0, tab);
        std::string rel = line.substr(tab + 1);
        for (auto& c : rel)
            if (c == '\\')
                c = '/';
        if (rel.empty() || rel.size() > 1024) {
            std::fwprintf(stderr, L"bad relative path\n");
            return 1;
        }
        std::wstring src = utf8ToWide(srcUtf8);
        std::ifstream f(std::filesystem::path(src), std::ios::binary | std::ios::ate);
        if (!f) {
            std::fwprintf(stderr, L"cannot open %ls\n", src.c_str());
            return 1;
        }
        std::streamoff size = f.tellg();
        if (size < 0 || size > (std::streamoff)(256ll << 20)) {
            std::fwprintf(stderr, L"bad size %ls\n", src.c_str());
            return 1;
        }
        f.seekg(0);
        uint16_t plen = (uint16_t)rel.size();
        appendU16(raw, plen);
        raw.insert(raw.end(), rel.begin(), rel.end());
        appendU64(raw, (uint64_t)size);
        size_t dataOff = raw.size();
        raw.resize(dataOff + (size_t)size);
        if (size > 0 && !f.read((char*)raw.data() + dataOff, size)) {
            std::fwprintf(stderr, L"cannot read %ls\n", src.c_str());
            return 1;
        }
        ++count;
    }
    if (count == 0) {
        std::fwprintf(stderr, L"empty file list\n");
        return 1;
    }
    std::memcpy(raw.data() + 8, &count, 4);

    lzma_options_lzma opt{};
    if (lzma_lzma_preset(&opt, 9)) {
        std::fwprintf(stderr, L"lzma preset error\n");
        return 1;
    }
    opt.dict_size = 64u << 20;
    opt.lc = 3;
    opt.lp = 0;
    opt.pb = 2;
    opt.mode = LZMA_MODE_NORMAL;
    opt.nice_len = 273;
    opt.mf = LZMA_MF_BT4;
    opt.depth = 48;
    lzma_options_bcj bcj{};
    bcj.start_offset = 0;
    lzma_filter filters[] = {{LZMA_FILTER_X86, &bcj}, {LZMA_FILTER_LZMA2, &opt}, {LZMA_VLI_UNKNOWN, nullptr}};
    size_t outCap = lzma_stream_buffer_bound(raw.size());
    std::vector<uint8_t> comp(outCap);
    size_t outPos = 0;
    lzma_ret ret = lzma_stream_buffer_encode(filters, LZMA_CHECK_CRC64, nullptr, raw.data(), raw.size(), comp.data(),
                                             &outPos, comp.size());
    if (ret != LZMA_OK) {
        std::fwprintf(stderr, L"lzma encode error %d\n", (int)ret);
        return 1;
    }
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        std::fwprintf(stderr, L"cannot write %ls\n", argv[1]);
        return 1;
    }
    out.write((const char*)comp.data(), (std::streamsize)outPos);
    out.close();
    if (!out) {
        std::fwprintf(stderr, L"write error\n");
        return 1;
    }
    std::fwprintf(stdout, L"packed %u files: raw %.2f MiB -> xz %.2f MiB\n", count, raw.size() / 1048576.0,
                  outPos / 1048576.0);
    return 0;
}
