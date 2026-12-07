#include "log.hpp"

#include "log_rules.hpp"
#include "redact_rules.hpp"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace st {
namespace {
// A CRITICAL_SECTION (recursive) rather than std::mutex: if a fault ever escapes
// while a line is being written, the SEH handler's own Log must not self-deadlock.
struct Lock {
    CRITICAL_SECTION cs;
    Lock() { InitializeCriticalSection(&cs); }
};
Lock& Mu() {
    static Lock lock;
    return lock;
}
struct Guard {
    Guard() { EnterCriticalSection(&Mu().cs); }
    ~Guard() { LeaveCriticalSection(&Mu().cs); }
};
FILE* g_file = nullptr;
std::wstring g_dir;              // the folder LogInit opened
std::uint64_t g_bytes = 0;       // written to g_file since it was opened
unsigned g_rotations = 0;        // round 49: earlier logs moved aside (start + size cap)
ULONGLONG g_t0 = 0;
bool g_stdout = false;
volatile long g_redact = 1;  // round 48 (M14 G24)

// Recent-lines ring (under the same lock as the file).
LogLine g_ring[kLogRingLines];
std::uint64_t g_ring_seq = 0;  // seq of the newest line

void RingPush(const char* line) {
    LogLine& slot = g_ring[g_ring_seq % kLogRingLines];
    slot.seq = ++g_ring_seq;
    std::size_t n = std::strlen(line);
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) --n;
    if (n >= sizeof(slot.text)) n = sizeof(slot.text) - 1;
    std::memcpy(slot.text, line, n);
    slot.text[n] = 0;
}

// Round 49 (M15 G132 + M2 G13): stranded_together.log -> .prev.log -> .prev2.log -> .prev3.log (logrules::RotationPlan). The
// current log is moved first (to a temporary name): when that fails (another ds.exe has it open, _SH_DENYWR) nothing is
// shifted, so a second game never pushes the running game's logs out. Caller holds the lock; the file is closed.
bool RotateLocked(const std::wstring& dir) {
    const std::wstring cur = dir + L"\\" + logrules::LogNameW(0);
    if (GetFileAttributesW(cur.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    const std::wstring moving = cur + L".rotating";
    DeleteFileW(moving.c_str());
    if (!MoveFileExW(cur.c_str(), moving.c_str(), 0)) return false;
    for (const auto& step : logrules::RotationPlan(logrules::kKeepPrevious)) {
        const std::wstring from = step.first == 0 ? moving : dir + L"\\" + logrules::LogNameW(step.first);
        if (step.second < 0) DeleteFileW(from.c_str());
        else MoveFileExW(from.c_str(), (dir + L"\\" + logrules::LogNameW(step.second)).c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    ++g_rotations;
    return true;
}

// Under the lock, after a line: past the size cap the file is closed, rotated and reopened, and says so on its first line.
void CapLocked(double t) {
    if (!g_file || g_bytes < logrules::kMaxLogBytes) return;
    std::fclose(g_file);
    g_file = nullptr;
    const bool rotated = RotateLocked(g_dir);
    g_file = _wfsopen((g_dir + L"\\" + logrules::LogNameW(0)).c_str(), rotated ? L"w" : L"a", _SH_DENYWR);
    g_bytes = 0;
    if (g_file) {
        std::fprintf(g_file, "[%9.3f][%5lu] [log] continued: this run's log reached %llu MB, its earlier part is %s\n", t,
                     GetCurrentThreadId(), static_cast<unsigned long long>(logrules::kMaxLogBytes >> 20),
                     rotated ? logrules::LogName(1).c_str() : "lost (it could not be moved)");
        std::fflush(g_file);
    }
}
}  // namespace

void LogInit(const std::wstring& dir) {
    Guard lock;
    if (g_file) return;
    g_t0 = GetTickCount64();
    CreateDirectoryW(dir.c_str(), nullptr);
    RotateLocked(dir);
    g_file = _wfsopen((dir + L"\\" + logrules::LogNameW(0)).c_str(), L"w", _SH_DENYWR);
    g_dir = dir;
    g_bytes = 0;
}

std::wstring LogDir() {
    Guard lock;
    return g_dir;
}

unsigned LogRotations() {
    Guard lock;
    return g_rotations;
}

void Log(const char* fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (g_redact) redact::RedactLine(buf, std::strlen(buf));  // round 48 (M14 G24): no SteamID, public IP or code in the log
    Guard lock;
    const double t = (GetTickCount64() - g_t0) / 1000.0;
    char line[2200];
    std::snprintf(line, sizeof(line), "[%9.3f][%5lu] %s\n", t, GetCurrentThreadId(), buf);
    OutputDebugStringA(line);
    RingPush(line);
    if (g_stdout) {
        std::fputs(line, stdout);
        std::fflush(stdout);
    }
    if (g_file) {
        std::fputs(line, g_file);
        std::fflush(g_file);
        g_bytes += std::strlen(line);
        CapLocked(t);
    }
}

std::size_t LogCopyRecent(std::uint64_t after_seq, LogLine* out, std::size_t max) {
    if (!out || !max) return 0;
    Guard lock;
    const std::uint64_t newest = g_ring_seq;
    const std::uint64_t oldest = newest > kLogRingLines ? newest - kLogRingLines + 1 : 1;
    std::uint64_t first = after_seq + 1 > oldest ? after_seq + 1 : oldest;
    if (newest >= first && newest - first + 1 > max) first = newest - max + 1;  // keep the newest `max`
    std::size_t n = 0;
    for (std::uint64_t s = first; s <= newest && n < max; ++s) {
        // slot for seq s is (s - 1) % ring (RingPush stores seq k at index (k - 1) % ring)
        out[n++] = g_ring[(s - 1) % kLogRingLines];
    }
    return n;
}

std::uint64_t LogNewestSeq() {
    Guard lock;
    return g_ring_seq;
}

// ---------------------------------------------------------------- LogLater (worker threads)
namespace {
struct LaterLine {
    double t;
    unsigned long tid;
    char text[512];
};
constexpr unsigned kLaterLines = 64;
SRWLOCK g_later_lock = SRWLOCK_INIT;
LaterLine g_later[kLaterLines];
unsigned g_later_head = 0, g_later_n = 0, g_later_dropped = 0;
}  // namespace

void LogLater(const char* fmt, ...) {
    LaterLine l;
    l.t = (GetTickCount64() - g_t0) / 1000.0;
    l.tid = GetCurrentThreadId();
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(l.text, sizeof(l.text), fmt, ap);
    va_end(ap);
    AcquireSRWLockExclusive(&g_later_lock);
    if (g_later_n < kLaterLines) g_later[(g_later_head + g_later_n++) % kLaterLines] = l;
    else ++g_later_dropped;
    ReleaseSRWLockExclusive(&g_later_lock);
}

void LogFlushLater() {
    for (int guard = 0; guard < 2 * static_cast<int>(kLaterLines); ++guard) {
        LaterLine l{};
        unsigned dropped = 0;
        AcquireSRWLockExclusive(&g_later_lock);
        const bool have = g_later_n > 0;
        if (have) l = g_later[g_later_head], g_later_head = (g_later_head + 1) % kLaterLines, --g_later_n;
        else dropped = g_later_dropped, g_later_dropped = 0;
        ReleaseSRWLockExclusive(&g_later_lock);
        if (!have) {
            if (dropped) Log("(%u worker-thread log lines dropped: the ring was full)", dropped);
            return;
        }
        Log("%s (at %.3f, thread %lu)", l.text, l.t, l.tid);
    }
}

void LogSetRedact(bool on) { InterlockedExchange(&g_redact, on ? 1 : 0); }
bool LogRedactOn() { return g_redact != 0; }

void LogToStdout(bool on) {
    if (!g_t0) g_t0 = GetTickCount64();
    g_stdout = on;
}

void LogShutdown() {
    Guard lock;
    if (g_file) std::fclose(g_file);
    g_file = nullptr;
}

}  // namespace st
