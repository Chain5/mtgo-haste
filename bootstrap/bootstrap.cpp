// Injected into MTGO. Its only job is to start the C# agent inside the CLR that MTGO is already running.

#include <filesystem>
#include <memory>

#include <windows.h>

// mingw-w64 ships no metahost.h, so these are the CLR hosting interfaces, truncated after the last method used here.
// The method order is the binary contract, so each skipped method keeps a placeholder.
// Keep them outside the anonymous namespace: otherwise GCC concludes that nothing implements them and deletes the
// calls.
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

struct ComReleaser {
    void operator()(IUnknown* object) const { object->Release(); }
};
template <typename T>
using ComPtr = std::unique_ptr<T, ComReleaser>;

HMODULE bootstrapModule = nullptr;

HRESULT startAgent() {
    // Look it up, do not load it: if it is missing, this is not a .NET Framework process.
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

    void* instance = nullptr;
    HRESULT result = createInstance(ClsidMetaHost, IidMetaHost, &instance);
    if (FAILED(result)) {
        return result;
    }
    const ComPtr<ICLRMetaHost> metaHost(static_cast<ICLRMetaHost*>(instance));

    result = metaHost->GetRuntime(L"v4.0.30319", IidRuntimeInfo, &instance);
    if (FAILED(result)) {
        return result;
    }
    const ComPtr<ICLRRuntimeInfo> runtimeInfo(static_cast<ICLRRuntimeInfo*>(instance));

    result = runtimeInfo->GetInterface(ClsidRuntimeHost, IidRuntimeHost, &instance);
    if (FAILED(result)) {
        return result;
    }
    const ComPtr<ICLRRuntimeHost> runtimeHost(static_cast<ICLRRuntimeHost*>(instance));

    DWORD agentResult = 0;
    result = runtimeHost->ExecuteInDefaultAppDomain(
        agentPath.c_str(), L"Haste.Agent.EntryPoint", L"Start", L"", &agentResult);
    return SUCCEEDED(result) && agentResult != 0 ? E_FAIL : result;
}

} // namespace

// Thread routine that the injector runs in MTGO. Returns 0, or the HRESULT of the step that failed.
extern "C" __declspec(dllexport) DWORD WINAPI Launch(void*) {
    try {
        return static_cast<DWORD>(startAgent());
    } catch (...) {
        return static_cast<DWORD>(E_UNEXPECTED); // An exception escaping this thread would crash MTGO.
    }
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        bootstrapModule = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}
