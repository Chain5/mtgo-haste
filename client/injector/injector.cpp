#include "injector.h"

#include <cstdio>
#include <cwchar>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <windows.h>
#include <tlhelp32.h> // after windows.h, which it depends on

namespace haste {

namespace {

constexpr DWORD RemoteCallTimeoutMs = 30'000;

struct HandleCloser {
    using pointer = HANDLE;
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using UniqueHandle = std::unique_ptr<HANDLE, HandleCloser>;

[[noreturn]] void fail(const std::string& step, DWORD code) {
    char hexCode[16];
    std::snprintf(hexCode, sizeof hexCode, "0x%08lX", code);
    throw std::runtime_error(step + " failed (" + hexCode + ")");
}

DWORD callRemote(HANDLE process, LPTHREAD_START_ROUTINE function, void* parameter, const char* step) {
    const UniqueHandle thread(CreateRemoteThread(process, nullptr, 0, function, parameter, 0, nullptr));
    if (!thread) {
        fail(step, GetLastError());
    }
    if (WaitForSingleObject(thread.get(), RemoteCallTimeoutMs) != WAIT_OBJECT_0) {
        throw std::runtime_error(std::string(step) + " timed out");
    }
    DWORD exitCode = 0;
    if (!GetExitCodeThread(thread.get(), &exitCode)) {
        fail(step, GetLastError());
    }
    return exitCode;
}

// Reads the module list, because the exit code of a remote LoadLibraryW holds only the low 32 bits of the address.
std::uint8_t* findRemoteModule(DWORD processId, const std::wstring& moduleName) {
    HANDLE snapshotHandle = INVALID_HANDLE_VALUE;
    do {
        snapshotHandle = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, processId);
    } while (snapshotHandle == INVALID_HANDLE_VALUE && GetLastError() == ERROR_BAD_LENGTH); // documented: retry
    if (snapshotHandle == INVALID_HANDLE_VALUE) {
        fail("Listing the modules of the process", GetLastError());
    }

    const UniqueHandle snapshot(snapshotHandle);
    MODULEENTRY32W module{};
    module.dwSize = sizeof module;
    for (BOOL hasModule = Module32FirstW(snapshot.get(), &module); hasModule; hasModule = Module32NextW(snapshot.get(), &module)) {
        if (_wcsicmp(module.szModule, moduleName.c_str()) == 0) {
            return module.modBaseAddr;
        }
    }
    return nullptr;
}

std::ptrdiff_t exportOffset(const std::filesystem::path& libraryPath, const char* exportName) {
    const HMODULE library = LoadLibraryExW(libraryPath.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (library == nullptr) {
        fail("Reading the bootstrap DLL", GetLastError());
    }
    const FARPROC function = GetProcAddress(library, exportName);
    const std::ptrdiff_t offset = reinterpret_cast<std::uint8_t*>(function) - reinterpret_cast<std::uint8_t*>(library);
    FreeLibrary(library);
    if (function == nullptr) {
        throw std::runtime_error("The bootstrap DLL has no Launch export");
    }
    return offset;
}

} // namespace

void injectAgent(std::uint32_t processId, const std::filesystem::path& bootstrapPath) {
    const std::ptrdiff_t launchOffset = exportOffset(bootstrapPath, "Launch");

    const UniqueHandle process(OpenProcess(
        PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
        FALSE,
        processId));
    if (!process) {
        fail("Opening the process", GetLastError());
    }

    const std::wstring path = bootstrapPath.wstring();
    const SIZE_T pathSize = (path.size() + 1) * sizeof(wchar_t);
    void* remotePath = VirtualAllocEx(process.get(), nullptr, pathSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (remotePath == nullptr) {
        fail("Allocating memory in the process", GetLastError());
    }
    if (!WriteProcessMemory(process.get(), remotePath, path.c_str(), pathSize, nullptr)) {
        fail("Writing into the process", GetLastError());
    }

    // kernel32 is loaded at the same address in every process of the same bitness.
    const auto loadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW")));
    // Freed only after the remote call returns: if it throws (e.g. on a timeout), the remote thread may still read the
    // path, so the memory is deliberately leaked.
    callRemote(process.get(), loadLibrary, remotePath, "Loading the bootstrap DLL");
    VirtualFreeEx(process.get(), remotePath, 0, MEM_RELEASE);

    std::uint8_t* remoteLibrary = findRemoteModule(processId, bootstrapPath.filename().wstring());
    if (remoteLibrary == nullptr) {
        throw std::runtime_error("The process did not load the bootstrap DLL");
    }

    const auto launch = reinterpret_cast<LPTHREAD_START_ROUTINE>(remoteLibrary + launchOffset);
    const DWORD launchResult = callRemote(process.get(), launch, nullptr, "Starting the agent");
    if (launchResult != 0) {
        fail("Starting the agent", launchResult);
    }
}

std::vector<std::uint32_t> findProcesses(const std::wstring& executableName) {
    const HANDLE snapshotHandle = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshotHandle == INVALID_HANDLE_VALUE) {
        fail("Listing the processes", GetLastError());
    }

    const UniqueHandle snapshot(snapshotHandle);
    std::vector<std::uint32_t> processIds;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof entry;
    for (BOOL hasEntry = Process32FirstW(snapshot.get(), &entry); hasEntry; hasEntry = Process32NextW(snapshot.get(), &entry)) {
        if (_wcsicmp(entry.szExeFile, executableName.c_str()) == 0) {
            processIds.push_back(entry.th32ProcessID);
        }
    }
    return processIds;
}

} // namespace haste
