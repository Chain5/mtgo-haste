#include <windows.h>

#include <cstdio>
#include <cwchar>
#include <exception>

#include "injector.h"

int wmain(int argumentCount, wchar_t** arguments) {
    const unsigned long processId = argumentCount == 2 ? std::wcstoul(arguments[1], nullptr, 10) : 0;
    if (processId == 0) {
        std::fputs("Usage: haste-inject <MTGO process id>\n", stderr);
        return 2;
    }

    try {
        wchar_t executablePath[MAX_PATH];
        GetModuleFileNameW(nullptr, executablePath, MAX_PATH);
        haste::injectAgent(processId, std::filesystem::path(executablePath).replace_filename(L"Haste.Bootstrap.dll"));
        std::puts("Agent started");
        return 0;
    } catch (const std::exception& exception) {
        std::fprintf(stderr, "%s\n", exception.what());
        return 1;
    }
}
