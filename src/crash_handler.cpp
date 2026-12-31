#include "crash_handler.h"

#include <atomic>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbghelp.h>
#include <direct.h>
#else
#include <cstdlib>
#endif

namespace {

constexpr uint32_t kForcedCrashCode = 0xE0000001u;

std::atomic<uint64_t> gForcedCrashFrame{0};
std::atomic<uint64_t> gFrame{0};
std::atomic<double> gGpuTotalMs{0.0};
std::atomic<double> gResolveMs{0.0};
std::atomic<double> gGiMs{0.0};
std::atomic<double> gDenoiseMs{0.0};
std::atomic<double> gVolumetricMs{0.0};

char gGpuName[256] = "unknown";
char gApiVersion[64] = "unknown";
char gDriverName[128] = "unknown";
char gDriverInfo[256] = "unknown";
char gDriverHex[32] = "unknown";
char gNote[512] = "none";
char gReason[256] = "none";

void copyText(char* dst, size_t dstSize, const char* src) {
#ifdef _WIN32
    if (src == nullptr) return;
    strncpy_s(dst, dstSize, src, _TRUNCATE);
#else
    if (src == nullptr || dstSize == 0) return;
    std::snprintf(dst, dstSize, "%s", src);
#endif
}

#ifdef _WIN32
BOOL WINAPI consoleCtrlHandler(DWORD) { return FALSE; }

void ensureCrashDir() {
    _mkdir("build");
    _mkdir("build/crash");
}

LONG WINAPI unhandledFilter(EXCEPTION_POINTERS* info) {
    ensureCrashDir();
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const DWORD pid = GetCurrentProcessId();
    const unsigned long long tick = static_cast<unsigned long long>(GetTickCount64());
    char basePath[260] = {};
    std::snprintf(basePath, sizeof(basePath), "build/crash/crash_%04u%02u%02u_%02u%02u%02u_p%lu_t%llu",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
        static_cast<unsigned long>(pid), tick);
    char dmpPath[300] = {};
    char gpuPath[300] = {};
    std::snprintf(dmpPath, sizeof(dmpPath), "%s.dmp", basePath);
    std::snprintf(gpuPath, sizeof(gpuPath), "%s_gpu.txt", basePath);

    const DWORD code = (info != nullptr && info->ExceptionRecord != nullptr)
        ? info->ExceptionRecord->ExceptionCode : 0;
    const void* address = (info != nullptr && info->ExceptionRecord != nullptr)
        ? info->ExceptionRecord->ExceptionAddress : nullptr;

    FILE* gpu = nullptr;
    if (fopen_s(&gpu, gpuPath, "wb") == 0 && gpu != nullptr) {
        const uint64_t frame = gFrame.load(std::memory_order_relaxed);
        const double total = gGpuTotalMs.load(std::memory_order_relaxed);
        const double resolve = gResolveMs.load(std::memory_order_relaxed);
        const double gi = gGiMs.load(std::memory_order_relaxed);
        const double denoise = gDenoiseMs.load(std::memory_order_relaxed);
        const double volumetric = gVolumetricMs.load(std::memory_order_relaxed);
        std::fprintf(gpu,
            "vk_triangle GPU diagnostics dump\n"
            "local_time=%04u-%02u-%02u %02u:%02u:%02u\n"
            "pid=%lu\n"
            "forced_reason=%s\n"
            "exception_code=0x%08lx\n"
            "exception_address=%p\n"
            "frame=%llu\n"
            "last_note=%s\n"
            "gpu_total_ms=%.3f\n"
            "resolve_ms=%.3f\n"
            "gi_ms=%.3f\n"
            "denoise_ms=%.3f\n"
            "volumetric_ms=%.3f\n"
            "device_name=%s\n"
            "api_version=%s\n"
            "driver_name=%s\n"
            "driver_info=%s\n"
            "driver_version=0x%s\n",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
            static_cast<unsigned long>(pid), gReason, static_cast<unsigned long>(code), address,
            static_cast<unsigned long long>(frame), gNote, total, resolve, gi, denoise, volumetric,
            gGpuName, gApiVersion, gDriverName, gDriverInfo, gDriverHex);
        std::fclose(gpu);
        std::fprintf(stderr, "[crash] wrote GPU dump %s\n", gpuPath);
    } else {
        std::fprintf(stderr, "[crash] failed to write GPU dump %s\n", gpuPath);
    }

    HANDLE file = CreateFileA(dmpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    bool dumpOk = false;
    if (file != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei{};
        mei.ThreadId = GetCurrentThreadId();
        mei.ExceptionPointers = info;
        mei.ClientPointers = FALSE;
        const MINIDUMP_TYPE type = static_cast<MINIDUMP_TYPE>(
            MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory);
        dumpOk = MiniDumpWriteDump(GetCurrentProcess(), pid, file, type,
            info != nullptr ? &mei : nullptr, nullptr, nullptr) != FALSE;
        CloseHandle(file);
    }
    if (dumpOk) {
        std::fprintf(stderr, "[crash] wrote CPU minidump %s\n", dmpPath);
    } else {
        std::fprintf(stderr, "[crash] failed to write CPU minidump %s (err=%lu)\n",
            dmpPath, static_cast<unsigned long>(GetLastError()));
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

} // namespace

namespace CrashHandler {

void install() {
#ifdef _WIN32
    SetUnhandledExceptionFilter(unhandledFilter);
    SetConsoleCtrlHandler(consoleCtrlHandler, TRUE);
#endif
    std::printf("[crash] handler installed (CPU minidump + GPU diagnostics to build/crash)\n");
    std::fflush(stdout);
}

void setDeviceInfo(const char* gpuName, const char* apiVersion, const char* driverName,
                   const char* driverInfo, uint32_t driverVersion) {
    copyText(gGpuName, sizeof(gGpuName), gpuName);
    copyText(gApiVersion, sizeof(gApiVersion), apiVersion);
    copyText(gDriverName, sizeof(gDriverName), driverName);
    copyText(gDriverInfo, sizeof(gDriverInfo), driverInfo);
    std::snprintf(gDriverHex, sizeof(gDriverHex), "%08x", driverVersion);
}

void setFrameState(uint64_t frame, double gpuTotalMs, double resolveMs, double giMs,
                   double denoiseMs, double volumetricMs, const char* note) {
    gFrame.store(frame, std::memory_order_relaxed);
    gGpuTotalMs.store(gpuTotalMs, std::memory_order_relaxed);
    gResolveMs.store(resolveMs, std::memory_order_relaxed);
    gGiMs.store(giMs, std::memory_order_relaxed);
    gDenoiseMs.store(denoiseMs, std::memory_order_relaxed);
    gVolumetricMs.store(volumetricMs, std::memory_order_relaxed);
    if (note != nullptr) copyText(gNote, sizeof(gNote), note);
}

void setForcedCrashFrame(uint64_t frame) {
    gForcedCrashFrame.store(frame, std::memory_order_relaxed);
    std::printf("[crash] forced crash armed for frame %llu\n",
        static_cast<unsigned long long>(frame));
    std::fflush(stdout);
}

uint64_t forcedCrashFrame() {
    return gForcedCrashFrame.load(std::memory_order_relaxed);
}

void raiseNow(const char* reason) {
    copyText(gReason, sizeof(gReason), reason != nullptr ? reason : "forced");
    std::fprintf(stderr, "[crash] raising forced exception: %s\n", gReason);
    std::fflush(stderr);
#ifdef _WIN32
    RaiseException(kForcedCrashCode, 0, 0, nullptr);
#else
    std::abort();
#endif
}

} // namespace CrashHandler
