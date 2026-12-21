#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <exception>
#include <filesystem>
#include <vector>

#include <windows.h>

#include "injector.h"

namespace {

constexpr const char* Usage = "Usage: haste-inject [MTGO process id]\n";

// The process ID of the only running MTGO. Returns 0 if there is none or more than one, after printing why.
std::uint32_t findMtgo() {
    const std::vector<std::uint32_t> processIds = haste::findProcesses(L"MTGO.exe");
    if (processIds.empty()) {
        std::fputs("MTGO is not running: start it first\n", stderr);
        return 0;
    }
    if (processIds.size() > 1) {
        std::fputs("More than one MTGO is running. Choose one: haste-inject <process id>\n", stderr);
        for (const std::uint32_t processId : processIds) {
            std::fprintf(stderr, "  %lu\n", static_cast<unsigned long>(processId));
        }
        return 0;
    }
    std::printf("MTGO instance found: process %lu\n", static_cast<unsigned long>(processIds.front()));
    return processIds.front();
}

} // namespace

int wmain(int argumentCount, wchar_t** arguments) {
    if (argumentCount > 2) {
        std::fputs(Usage, stderr);
        return 2;
    }

    try {
        const bool hasProcessId = argumentCount == 2;
        const std::uint32_t processId = hasProcessId ? std::wcstoul(arguments[1], nullptr, 10) : findMtgo();
        if (processId == 0) {
            if (hasProcessId) {
                std::fputs(Usage, stderr);
            }
            return 2;
        }
        wchar_t executablePath[MAX_PATH];
        const DWORD pathLength = GetModuleFileNameW(nullptr, executablePath, MAX_PATH);
        if (pathLength == 0 || pathLength == MAX_PATH) {
            std::fputs("Cannot find the path of haste-inject.exe\n", stderr);
            return 1;
        }
        haste::injectAgent(processId, std::filesystem::path(executablePath).replace_filename(L"Haste.Bootstrap.dll"));
        std::puts("Agent started");
        return 0;
    } catch (const std::exception& exception) {
        std::fprintf(stderr, "%s\n", exception.what());
        return 1;
    }
}
