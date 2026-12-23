// A self-owned program that stands in for Node.js in the runner tests. It takes the runner's command line, opens the input
// file named after the command, and behaves as that file's first line says; the rest of the file is its payload.
#include <windows.h>

#include <fstream>
#include <iterator>
#include <string>

namespace {

void write(HANDLE to, const std::string& text) {
    DWORD done = 0;
    for (std::size_t at = 0; at < text.size(); at += done)
        if (!WriteFile(to, text.data() + at, static_cast<DWORD>(text.size() - at), &done, nullptr)) ExitProcess(9);
}

std::string quoted(const std::wstring& wide) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), n, nullptr, nullptr);
    std::string out = "\"";
    for (const char c : utf8) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + '"';
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    int command = 1;
    while (command < argc && std::wstring(argv[command]).rfind(L"inspect-", 0) != 0) ++command;
    if (command + 1 >= argc) return 8;
    std::ifstream in(argv[command + 1], std::ios::binary);
    std::string mode;
    std::getline(in, mode);
    const std::string payload((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);

    if (mode == "print" || mode == "fail") {
        write(out, payload);
        return mode == "print" ? 0 : 1;
    }
    if (mode == "complain") {
        write(GetStdHandle(STD_ERROR_HANDLE), payload);
        return 1;
    }
    if (mode == "silent") return 0;
    if (mode == "hang") Sleep(INFINITE);
    if (mode == "endless") {
        write(out, R"({"normalized_result":{"types":[{})");
        std::string more;
        for (int i = 0; i < 4096; ++i) more += ",{}";
        for (;;) write(out, more);
    }
    if (mode == "many") {   // payload: the envelope's beginning; then 200,000 entries, about 12 MB
        write(out, payload);
        std::string batch;
        for (int i = 0; i < 200000; ++i) {
            batch += (i ? "," : "") + std::string(R"({"name":"type_)") + std::to_string(i) + R"(","list":{"count":1,"of":[1,2]}})";
            if (batch.size() > 65536) {
                write(out, batch);
                batch.clear();
            }
        }
        write(out, batch);
        write(out, "]}}\n");
        return 0;
    }
    if (mode == "surroundings") {   // reports its command line and environment as list entries
        std::ofstream("written-by-the-child.txt") << "left behind";
        write(out, payload);
        std::string entries;
        for (int i = 1; i < argc; ++i) entries += (entries.empty() ? "" : ",") + std::string("{\"argument\":") + quoted(argv[i]) + "}";
        wchar_t* block = GetEnvironmentStringsW();
        for (const wchar_t* v = block; *v; v += wcslen(v) + 1)
            if (*v != L'=') entries += ",{\"variable\":" + quoted(v) + "}";
        FreeEnvironmentStringsW(block);
        entries += ",{\"priority\":" + std::to_string(GetPriorityClass(GetCurrentProcess())) + "}";
        write(out, entries + "]}}");
        return 0;
    }
    return 7;
}
