// Injected into MTGO. Its only job is to start the C# agent inside the CLR that MTGO is already running.

#include <windows.h>

#include <filesystem>

// mingw-w64 ships no metahost.h. These are the CLR hosting interfaces cut after the last method used here: the order
// of the methods is the binary contract, so a placeholder stands for each one that is skipped.
// Keep them out of the anonymous namespace: GCC would conclude that nothing implements them and delete the calls.
struct ICLRMetaHost : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetRuntime(LPCWSTR version, REFIID interfaceId, void** runtime) = 0;
};

struct ICLRRuntimeInfo : IUnknown {
    virtual void STDMETHODCALLTYPE GetVersionString() = 0;
    virtual void STDMETHODCALLTYPE GetRuntimeDirectory() = 0;
    virtual void STDMETHODCALLTYPE IsLoaded() = 0;
    virtual void STDMETHODCALLTYPE LoadErrorString() = 0;
    virtual void STDMETHODCALLTYPE LoadLibrarySkipped() = 0;
    virtual void STDMETHODCALLTYPE GetProcAddressSkipped() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFCLSID classId, REFIID interfaceId, void** instance) = 0;
};

struct ICLRRuntimeHost : IUnknown {
    virtual void STDMETHODCALLTYPE Start() = 0;
    virtual void STDMETHODCALLTYPE Stop() = 0;
    virtual void STDMETHODCALLTYPE SetHostControl() = 0;
    virtual void STDMETHODCALLTYPE GetCLRControl() = 0;
    virtual void STDMETHODCALLTYPE UnloadAppDomain() = 0;
    virtual void STDMETHODCALLTYPE ExecuteInAppDomain() = 0;
    virtual void STDMETHODCALLTYPE GetCurrentAppDomainId() = 0;
    virtual void STDMETHODCALLTYPE ExecuteApplication() = 0;
    virtual HRESULT STDMETHODCALLTYPE ExecuteInDefaultAppDomain(
        LPCWSTR assemblyPath, LPCWSTR typeName, LPCWSTR methodName, LPCWSTR argument, DWORD* result) = 0;
};

namespace {

constexpr GUID ClsidMetaHost{0x9280188d, 0x0e8e, 0x4867, {0xb3, 0x0c, 0x7f, 0xa8, 0x38, 0x84, 0xe8, 0xde}};
constexpr GUID IidMetaHost{0xd332db9e, 0xb9b3, 0x4125, {0x82, 0x07, 0xa1, 0x48, 0x84, 0xf5, 0x32, 0x16}};
constexpr GUID IidRuntimeInfo{0xbd39d1d2, 0xba2f, 0x486a, {0x89, 0xb0, 0xb4, 0xb0, 0xcb, 0x46, 0x68, 0x91}};
constexpr GUID ClsidRuntimeHost{0x90f1a06e, 0x7712, 0x4762, {0x86, 0xb5, 0x7a, 0x5e, 0xba, 0x6b, 0xdb, 0x02}};
constexpr GUID IidRuntimeHost{0x90f1a06c, 0x7712, 0x4762, {0x86, 0xb5, 0x7a, 0x5e, 0xba, 0x6b, 0xdb, 0x02}};

using CreateInstance = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);

HMODULE bootstrapModule = nullptr;

HRESULT startAgent() {
    // Looked up, not loaded: if it is missing, the process is not a .NET Framework one.
    const HMODULE mscoree = GetModuleHandleW(L"mscoree.dll");
    if (mscoree == nullptr) {
        return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    }
    const auto createInstance =
        reinterpret_cast<CreateInstance>(reinterpret_cast<void*>(GetProcAddress(mscoree, "CLRCreateInstance")));
    if (createInstance == nullptr) {
        return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    }

    wchar_t modulePath[MAX_PATH];
    const DWORD pathLength = GetModuleFileNameW(bootstrapModule, modulePath, MAX_PATH);
    if (pathLength == 0 || pathLength == MAX_PATH) {
        return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    }
    const std::filesystem::path agentPath = std::filesystem::path(modulePath).replace_filename(L"Haste.Agent.dll");

    ICLRMetaHost* metaHost = nullptr;
    ICLRRuntimeInfo* runtimeInfo = nullptr;
    ICLRRuntimeHost* runtimeHost = nullptr;
    DWORD agentResult = 0;

    HRESULT result = createInstance(ClsidMetaHost, IidMetaHost, reinterpret_cast<void**>(&metaHost));
    if (SUCCEEDED(result)) {
        result = metaHost->GetRuntime(L"v4.0.30319", IidRuntimeInfo, reinterpret_cast<void**>(&runtimeInfo));
    }
    if (SUCCEEDED(result)) {
        result = runtimeInfo->GetInterface(ClsidRuntimeHost, IidRuntimeHost, reinterpret_cast<void**>(&runtimeHost));
    }
    if (SUCCEEDED(result)) {
        result = runtimeHost->ExecuteInDefaultAppDomain(
            agentPath.c_str(), L"Haste.Agent.EntryPoint", L"Start", L"", &agentResult);
    }

    if (runtimeHost != nullptr) {
        runtimeHost->Release();
    }
    if (runtimeInfo != nullptr) {
        runtimeInfo->Release();
    }
    if (metaHost != nullptr) {
        metaHost->Release();
    }
    return SUCCEEDED(result) && agentResult != 0 ? E_FAIL : result;
}

} // namespace

// Thread routine called by the injector. Returns 0, or the HRESULT of the step that failed.
extern "C" __declspec(dllexport) DWORD WINAPI Launch(void*) {
    try {
        return static_cast<DWORD>(startAgent());
    } catch (...) {
        return static_cast<DWORD>(E_UNEXPECTED); // An exception leaving this thread would take MTGO down.
    }
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        bootstrapModule = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}
