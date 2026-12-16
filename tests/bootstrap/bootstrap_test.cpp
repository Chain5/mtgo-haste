#include <windows.h>

#include <cstdio>

int wmain(int argumentCount, wchar_t** arguments) {
    if (argumentCount != 2) {
        std::fputs("Usage: bootstrap_test <Haste.Bootstrap.dll>\n", stderr);
        return 2;
    }
    const HMODULE mscoree = LoadLibraryW(L"mscoree.dll"); // the fake one, next to this executable
    const HMODULE bootstrap = LoadLibraryW(arguments[1]);
    if (mscoree == nullptr || bootstrap == nullptr) {
        std::fputs("bootstrap test: a DLL did not load\n", stderr);
        return 1;
    }

    const auto hasStartedAgent =
        reinterpret_cast<BOOL(WINAPI*)()>(reinterpret_cast<void*>(GetProcAddress(mscoree, "HasStartedAgent")));
    const auto launch =
        reinterpret_cast<LPTHREAD_START_ROUTINE>(reinterpret_cast<void*>(GetProcAddress(bootstrap, "Launch")));
    if (hasStartedAgent == nullptr || launch == nullptr) {
        std::fputs("bootstrap test: an export is missing\n", stderr);
        return 1;
    }

    const DWORD result = launch(nullptr);
    if (result != 0 || !hasStartedAgent()) {
        std::fprintf(stderr, "bootstrap test: the agent was not started (0x%08lX)\n", result);
        return 1;
    }
    std::puts("bootstrap test: OK");
    return 0;
}
