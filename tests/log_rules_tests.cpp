// Round 49 (M15 G132 + M2 G13): crash evidence. The pure rules (native/mod/log_rules.hpp) and, for real in this process,
// crash_dump.cpp's writer (a guarded access violation seen by a vectored handler, as seh_guard's detour sees the game's) and
// log.cpp's start rotation.
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "crash_dump.hpp"
#include "log.hpp"
#include "log_rules.hpp"

namespace lr = st::logrules;

namespace {
int g_checks = 0, g_failures = 0;
void Check(bool ok, const char* what, int line) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("FAIL (line %d): %s\n", line, what);
    }
}
#define CHECK(x) Check((x), #x, __LINE__)

void Names() {
    CHECK(lr::LogName(0) == "stranded_together.log");
    CHECK(lr::LogName(1) == "stranded_together.prev.log");
    CHECK(lr::LogName(2) == "stranded_together.prev2.log");
    CHECK(lr::LogName(3) == "stranded_together.prev3.log");
    CHECK(lr::LogNameW(1) == L"stranded_together.prev.log");
    const auto plan = lr::RotationPlan(3);
    CHECK(plan.size() == 4);
    CHECK(plan[0].first == 3 && plan[0].second == -1);  // the oldest goes first
    CHECK(plan[1].first == 2 && plan[1].second == 3);
    CHECK(plan[2].first == 1 && plan[2].second == 2);
    CHECK(plan[3].first == 0 && plan[3].second == 1);   // the current log last
    CHECK(lr::RotationPlan(0).size() == 1 && lr::RotationPlan(0)[0].second == -1);
}

void IniMasking() {
    CHECK(lr::MaskIniValue("secret", "K7RD3WQ9MP2XVB6TZHN4") == "<redacted>");
    CHECK(lr::MaskIniValue("link_secret", "abc") == "<redacted>");
    CHECK(lr::MaskIniValue("join_code", "DST1-AAAA") == "<redacted>");
    CHECK(lr::MaskIniValue("code", "x") == "<redacted>");
    CHECK(lr::MaskIniValue("secret", "") == "");
    CHECK(lr::MaskIniValue("name", "Taylor") == "<name, 6 chars>");
    CHECK(lr::MaskIniValue("role", "guest") == "guest");
    CHECK(lr::MaskIniValue("peer_steam_id", "76561198012345678") == "7656119XXXXXX5678");
    CHECK(lr::MaskIniValue("peer_steam_id", "76561202255233023") == "7656120XXXXXX3023");  // an individual SteamID64 above 7656119...
    CHECK(lr::MaskIniValue("udp_peer", "81.2.3.4") == "81.2.x.x");
    CHECK(lr::MaskIniValue("udp_peer", "192.168.1.20") == "192.168.1.20");   // private: kept (a LAN test needs it)
    CHECK(lr::MaskIniValue("udp_peer", "127.0.0.1") == "127.0.0.1");
    CHECK(lr::MaskIniValue("test_save", "C:\\Users\\robin\\Saves\\x") == "C:\\Users\\<user>\\Saves\\x");
    CHECK(lr::MaskIniValue("test_save", "d:/users/Some One/x") == "d:/users/<user>/x");
    CHECK(lr::MaskUserPaths("a C:\\Users\\bob\\x and D:\\Users\\eve\\f") == "a C:\\Users\\<user>\\x and D:\\Users\\<user>\\f");
    CHECK(lr::MaskUserPaths("C:\\Games\\DS").find("Games") != std::string::npos);
    CHECK(lr::MaskIniValue("note", "DST1-ABCDE-FGHIJ") == "DST1-<redacted>");
    const std::vector<std::pair<std::string, std::string>> kv = {{"role", "host"}, {"secret", "S3CR3T"}, {"name", "Sam"}, {"host_save", "1"}};
    const auto lines = lr::PackIniLines(kv, 1500);
    CHECK(lines.size() == 1 && lines[0] == "role=host secret=<redacted> name=<name, 3 chars> host_save=1");
    const auto narrow = lr::PackIniLines(kv, 20);
    CHECK(narrow.size() >= 3);
    for (const auto& l : narrow) CHECK(l.find("S3CR3T") == std::string::npos);
}

void Dumps() {
    // the game's crash reporter's codes (decompiled 0x141A19B30)
    for (std::uint32_t c : {0xC0000005u, 0xC0000006u, 0xC000001Du, 0xC0000025u, 0xC0000026u, 0x80000002u, 0xC000008Cu, 0xC0000096u, 0xC00000FDu})
        CHECK(lr::GameReportsCode(c));
    for (std::uint32_t c : {0x80000003u, 0x80000004u, 0xE06D7363u, 0x406D1388u, 0xC0000094u, 0xC0000007u, 0x40010006u})
        CHECK(!lr::GameReportsCode(c));
    CHECK(std::strcmp(lr::CodeName(0xC0000005u), "access violation") == 0);
    CHECK(lr::DumpName(2026, 12, 6, 9, 5, 7, 1234, false) == "crash-20261206-090507-1234.dmp");
    CHECK(lr::DumpName(2026, 12, 6, 9, 5, 7, 1234, true) == "crash-20261206-090507-1234-test.dmp");
    CHECK(lr::IsDumpName("crash-20261206-090507-1234.dmp") && lr::IsDumpName("crash-20261206-090507-1234-test.dmp") &&
          lr::IsDumpName("crash-20261206-090507-1.DMP"));
    CHECK(!lr::IsDumpName("crash-20261206-090507-.dmp") && !lr::IsDumpName("crash-2026120-090507-12.dmp") &&
          !lr::IsDumpName("crash-20261206-090507-1234.txt") && !lr::IsDumpName("error.txt"));
    CHECK(lr::IsTestDumpName("crash-20261206-090507-1234-test.dmp") && !lr::IsTestDumpName("crash-20261206-090507-1234.dmp"));
    const std::vector<std::string> names = {"crash-20261206-090507-9.dmp", "crash-20261201-000000-1.dmp", "notes.txt",
                                            "crash-20261203-120000-77-test.dmp", "crash-20261206-090507-9.txt", "crash-20261205-000000-5.dmp"};
    const auto del = lr::DumpsToDelete(names, 2);
    CHECK(del.size() == 2);
    CHECK(del.size() == 2 && del[0] == "crash-20261201-000000-1.dmp" && del[1] == "crash-20261203-120000-77-test.dmp");
    CHECK(lr::DumpsToDelete(names, 10).empty());
    CHECK(lr::DumpsToDelete(names, 0).size() == 4);
}

// ---- the writer, for real -------------------------------------------------------------------------------------------------
std::wstring g_tmp;
volatile int* volatile g_bad = nullptr;

LONG CALLBACK Veh(EXCEPTION_POINTERS* ep) {
    // what seh_guard's detour does for a fault the game reports (here: this test's own guarded one)
    if (ep && ep->ExceptionRecord && lr::GameReportsCode(static_cast<std::uint32_t>(ep->ExceptionRecord->ExceptionCode))) st::crash::OnFatal(ep);
    return EXCEPTION_CONTINUE_SEARCH;
}

__declspec(noinline) int Fault() {
    __try {
        *g_bad = 1;
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
}

std::vector<std::wstring> Files(const std::wstring& dir, const wchar_t* pattern) {
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\" + pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(fd.cFileName);
    while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

std::string ReadAll(const std::wstring& path) {
    std::string s;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return s;
    char b[4096];
    std::size_t n;
    while ((n = std::fread(b, 1, sizeof(b), f)) > 0) s.append(b, n);
    std::fclose(f);
    return s;
}

void Put(const std::wstring& path, const char* text) {
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (f) std::fputs(text, f), std::fclose(f);
}

void RemoveTree(const std::wstring& dir) {
    for (const std::wstring& n : Files(dir, L"*")) DeleteFileW((dir + L"\\" + n).c_str());
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && std::wcscmp(fd.cFileName, L".") && std::wcscmp(fd.cFileName, L".."))
                RemoveTree(dir + L"\\" + fd.cFileName);
        while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

void WriterForReal() {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    g_tmp = std::wstring(tmp) + L"st_log_rules_tests_" + std::to_wstring(GetCurrentProcessId());
    RemoveTree(g_tmp);
    CreateDirectoryW(g_tmp.c_str(), nullptr);
    // log.cpp: a start with an earlier log (and older ones) rotates them; nothing is truncated
    Put(g_tmp + L"\\stranded_together.log", "last run\n");
    Put(g_tmp + L"\\stranded_together.prev.log", "the run before\n");
    Put(g_tmp + L"\\stranded_together.prev3.log", "oldest\n");
    st::LogInit(g_tmp);
    st::Log("[test] first line of this run");
    CHECK(st::LogRotations() == 1);
    CHECK(ReadAll(g_tmp + L"\\stranded_together.prev.log") == "last run\n");
    CHECK(ReadAll(g_tmp + L"\\stranded_together.prev2.log") == "the run before\n");
    CHECK(GetFileAttributesW((g_tmp + L"\\stranded_together.prev3.log").c_str()) == INVALID_FILE_ATTRIBUTES);  // the oldest: deleted
    CHECK(st::LogDir() == g_tmp);

    // the cap: three old dumps (one a test dump) and their text files; after the crash the newest 3 remain
    const std::wstring crash = g_tmp + L"\\crash";
    CreateDirectoryW(crash.c_str(), nullptr);
    for (const wchar_t* n : {L"crash-20200101-000000-1.dmp", L"crash-20200102-000000-2.dmp", L"crash-20200103-000000-3-test.dmp"}) {
        Put(crash + L"\\" + n, "old");
        std::wstring t = crash + L"\\" + n;
        Put(t.substr(0, t.size() - 4) + L".txt", "old");
    }
    Put(crash + L"\\crash-20200104-000000-4.dmp.partial", "");  // a writer the process end cut off: removed by the next write
    st::crash::Init(g_tmp);
    CHECK(st::crash::On());
    PVOID veh = AddVectoredExceptionHandler(1, &Veh);
    CHECK(Fault() == 1);  // the guarded fault: dumped by the handler, then handled by the __except
    CHECK(Fault() == 1);  // a second fault: no second dump (once per process)
    RemoveVectoredExceptionHandler(veh);
    const auto dumps = Files(crash, L"crash-*.dmp");
    CHECK(dumps.size() == 3);
    std::wstring fresh;
    for (const std::wstring& d : dumps)
        if (d.find(L"crash-2020") != 0) fresh = d;
    CHECK(!fresh.empty());
    CHECK(GetFileAttributesW((crash + L"\\crash-20200101-000000-1.dmp").c_str()) == INVALID_FILE_ATTRIBUTES);  // the oldest went
    CHECK(GetFileAttributesW((crash + L"\\crash-20200101-000000-1.txt").c_str()) == INVALID_FILE_ATTRIBUTES);  // with its text
    if (!fresh.empty()) {
        const std::string bytes = ReadAll(crash + L"\\" + fresh);
        CHECK(bytes.size() > 1000 && bytes.compare(0, 4, "MDMP") == 0);
        const std::string txt = ReadAll(crash + L"\\" + fresh.substr(0, fresh.size() - 4) + L".txt");
        CHECK(txt.find("code 0xC0000005 (access violation)") != std::string::npos);
        CHECK(txt.find("write 0x0") != std::string::npos);
        CHECK(txt.find("st_log_rules_tests.exe+0x") != std::string::npos);
    }
    // the dev op's test dump (no exception), through the same writer
    char msg[512];
    CHECK(st::crash::WriteTestDump(msg, sizeof(msg)));
    CHECK(std::strstr(msg, "-test.dmp") != nullptr && std::strstr(msg, "no exception") != nullptr);
    CHECK(Files(crash, L"crash-*.dmp").size() == 3);  // still capped
    char status[512];
    st::crash::Status(status, sizeof(status));
    CHECK(std::strstr(status, "minidumps on") != nullptr && std::strstr(status, "written this run 2 (test 1)") != nullptr);
    CHECK(std::strstr(status, "faults at the exit 0") != nullptr);
    CHECK(Files(crash, L"*.partial").empty());  // written as .partial, renamed when complete
    // the armed tick fault: once
    st::crash::ArmTickFault();
    CHECK(st::crash::TakeTickFault() && !st::crash::TakeTickFault());
    CHECK(st::crash::FaultTarget() == nullptr);
    // the log has the writer's lines
    st::LogShutdown();
    const std::string log = ReadAll(g_tmp + L"\\stranded_together.log");
    CHECK(log.find("[crash] minidumps on:") != std::string::npos);
    CHECK(log.find("[crash] minidump written: crash\\crash-") != std::string::npos);
    RemoveTree(g_tmp);
}
}  // namespace

int main() {
    Names();
    IniMasking();
    Dumps();
    WriterForReal();
    std::printf("log rules tests: %d/%d passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
