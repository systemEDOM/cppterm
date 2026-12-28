// Single-file launcher for the Qt/legacy builds of CppTerm.
// Appends an XZ (LZMA2 + x86 BCJ) compressed archive to this stub; on first run the payload is
// extracted to %LOCALAPPDATA%\CppTerm\runtime\<bundleId>\ and cppterm.exe is started with the
// original command line. Later launches reuse the extracted runtime.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <lzma.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

const char kMagic[8] = {'R', 'T', 'Q', 'T', 'S', 'F', 'X', '2'};
const char kBlobMagic[8] = {'R', 'T', 'P', 'A', 'C', 'K', '0', '2'};

struct Footer {
    uint64_t compSize;
    uint64_t rawSize;
    uint64_t bundleId;
    char magic[8];
};
static_assert(sizeof(Footer) == 32, "unexpected footer layout");

std::wstring selfPath() {
    std::vector<wchar_t> buf(32768);
    DWORD n = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
    if (n == 0 || n >= buf.size())
        return std::wstring();
    return std::wstring(buf.data(), n);
}

bool readAt(HANDLE h, uint64_t off, void* dst, DWORD count) {
    LARGE_INTEGER li;
    li.QuadPart = (LONGLONG)off;
    if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN))
        return false;
    DWORD got = 0;
    return ReadFile(h, dst, count, &got, nullptr) && got == count;
}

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

bool pathExists(const std::wstring& p, bool wantDir) {
    DWORD a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES)
        return false;
    return wantDir ? ((a & FILE_ATTRIBUTE_DIRECTORY) != 0) : ((a & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

bool ensureDir(const std::wstring& dir) {
    if (dir.empty())
        return false;
    DWORD a = GetFileAttributesW(dir.c_str());
    if (a != INVALID_FILE_ATTRIBUTES)
        return (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    size_t pos = dir.find_last_of(L"\\/");
    if (pos != std::wstring::npos) {
        std::wstring parent = dir.substr(0, pos);
        if (parent.size() == 2 && parent[1] == L':')
            parent += L"\\";
        if (!parent.empty() && parent.size() < dir.size()) {
            if (!ensureDir(parent))
                return false;
        }
    }
    if (CreateDirectoryW(dir.c_str(), nullptr))
        return true;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}

bool writeAll(const std::wstring& path, const uint8_t* data, size_t size) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    size_t off = 0;
    bool ok = true;
    while (off < size) {
        DWORD chunk = (DWORD)std::min<size_t>(size - off, 16u * 1024u * 1024u);
        DWORD written = 0;
        if (!WriteFile(h, data + off, chunk, &written, nullptr) || written == 0) {
            ok = false;
            break;
        }
        off += written;
    }
    CloseHandle(h);
    return ok;
}

uint16_t readU16(const uint8_t*& p) {
    uint16_t v;
    std::memcpy(&v, p, 2);
    p += 2;
    return v;
}
uint32_t readU32(const uint8_t*& p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    p += 4;
    return v;
}
uint64_t readU64(const uint8_t*& p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    p += 8;
    return v;
}

// Parses the uncompressed RTPACK02 blob and writes every file below runtimeDir.
bool extractBlob(const std::vector<uint8_t>& raw, const std::wstring& runtimeDir) {
    if (raw.size() < 12 || std::memcmp(raw.data(), kBlobMagic, 8) != 0)
        return false;
    const uint8_t* p = raw.data() + 8;
    const uint8_t* end = raw.data() + raw.size();
    uint32_t count = readU32(p);
    if (count == 0 || count > 4096)
        return false;
    if (!ensureDir(runtimeDir))
        return false;
    for (uint32_t i = 0; i < count; ++i) {
        if ((size_t)(end - p) < 2)
            return false;
        uint16_t pathLen = readU16(p);
        if (pathLen == 0 || pathLen > 1024 || (size_t)(end - p) < (size_t)pathLen + 8)
            return false;
        std::string rel((const char*)p, pathLen);
        p += pathLen;
        uint64_t size64 = readU64(p);
        if (size64 > (256ull << 20) || size64 > (uint64_t)(end - p))
            return false;
        std::wstring relW = utf8ToWide(rel);
        for (auto& c : relW)
            if (c == L'/')
                c = L'\\';
        if (relW.empty() || relW[0] == L'\\' || (relW.size() > 1 && relW[1] == L':') ||
            relW.find(L"..") != std::wstring::npos)
            return false;
        size_t slash = relW.find_last_of(L'\\');
        if (slash != std::wstring::npos && !ensureDir(runtimeDir + L"\\" + relW.substr(0, slash)))
            return false;
        if (!writeAll(runtimeDir + L"\\" + relW, p, (size_t)size64))
            return false;
        p += (size_t)size64;
    }
    return p == end;
}

std::wstring commandArgsTail(const std::wstring& cmd) {
    size_t i = 0;
    if (!cmd.empty() && cmd[0] == L'"') {
        size_t e = cmd.find(L'"', 1);
        i = (e == std::wstring::npos) ? cmd.size() : e + 1;
    } else {
        size_t e = cmd.find_first_of(L" \t");
        i = (e == std::wstring::npos) ? cmd.size() : e;
    }
    return cmd.substr(i);
}

}  // namespace

int APIENTRY WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    auto fail = [](const wchar_t* msg) -> int {
        MessageBoxW(nullptr, msg, L"CppTerm", MB_ICONERROR | MB_OK);
        return 1;
    };

    std::wstring self = selfPath();
    HANDLE file = CreateFileW(self.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return fail(L"CppTerm: no se pudo abrir el ejecutable.");
    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(file, &fileSize) || fileSize.QuadPart < (LONGLONG)(sizeof(Footer) + 12)) {
        CloseHandle(file);
        return fail(L"CppTerm: paquete incompleto.");
    }
    Footer ft{};
    if (!readAt(file, (uint64_t)fileSize.QuadPart - sizeof(Footer), &ft, sizeof(Footer)) ||
        std::memcmp(ft.magic, kMagic, 8) != 0 || ft.compSize == 0 || ft.rawSize == 0 ||
        ft.compSize > (uint64_t)fileSize.QuadPart - sizeof(Footer)) {
        CloseHandle(file);
        return fail(L"CppTerm: cabecera del paquete no válida.");
    }
    uint64_t archiveOff = (uint64_t)fileSize.QuadPart - sizeof(Footer) - ft.compSize;

    wchar_t localApp[32768];
    DWORD ln = GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, 32768);
    std::wstring base = (ln > 0 && ln < 32768) ? std::wstring(localApp) : L".";
    wchar_t idBuf[32];
    std::swprintf(idBuf, 32, L"%016llx", (unsigned long long)ft.bundleId);
    std::wstring runtimeDir = base + L"\\CppTerm\\runtime\\" + idBuf;
    std::wstring appExe = runtimeDir + L"\\cppterm.exe";
    std::wstring marker = runtimeDir + L"\\.complete";

    if (!pathExists(marker, false) || !pathExists(appExe, false)) {
        std::vector<uint8_t> comp((size_t)ft.compSize);
        if (!readAt(file, archiveOff, comp.data(), (DWORD)comp.size())) {
            CloseHandle(file);
            return fail(L"CppTerm: no se pudo leer el paquete.");
        }
        std::vector<uint8_t> raw((size_t)ft.rawSize);
        uint64_t memlimit = UINT64_MAX;
        size_t inPos = 0, outPos = 0;
        lzma_ret ret = lzma_stream_buffer_decode(&memlimit, 0, nullptr, comp.data(), &inPos, comp.size(), raw.data(),
                                                 &outPos, raw.size());
        bool ok = ret == LZMA_OK && inPos == comp.size() && outPos == raw.size() && extractBlob(raw, runtimeDir);
        comp.clear();
        comp.shrink_to_fit();
        raw.clear();
        raw.shrink_to_fit();
        if (!ok) {
            DeleteFileW(marker.c_str());
            CloseHandle(file);
            return fail(
                L"CppTerm: no se pudo extraer el runtime (paquete dañado, espacio libre o permisos en LOCALAPPDATA).");
        }
        const uint8_t okBytes[2] = {'o', 'k'};
        if (!writeAll(marker, okBytes, 2)) {
            CloseHandle(file);
            return fail(L"CppTerm: no se pudo finalizar la extracción.");
        }
    }
    CloseHandle(file);

    std::wstring args = commandArgsTail(GetCommandLineW());
    std::wstring cmdLine = L"\"" + appExe + L"\"" + args;
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(appExe.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        wchar_t msg[512];
        std::swprintf(msg, 512, L"No se pudo iniciar CppTerm (error %lu).\nRuntime: %s", (unsigned long)GetLastError(),
                      runtimeDir.c_str());
        return fail(msg);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
