#include <windows.h>

#include <cwchar>

// No anonymous namespace: GCC would see that nothing here calls these methods and empty their vtable slots.
static bool hasStartedAgent = false;

struct FakeUnknown : IUnknown {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
};

// One per method the bootstrap must not call, in the order of the real interface.
#define UNEXPECTED(method) \
    virtual HRESULT STDMETHODCALLTYPE method() { return E_NOTIMPL; }

struct FakeRuntimeHost : FakeUnknown {
    UNEXPECTED(Start)
    UNEXPECTED(Stop)
    UNEXPECTED(SetHostControl)
    UNEXPECTED(GetCLRControl)
    UNEXPECTED(UnloadAppDomain)
    UNEXPECTED(ExecuteInAppDomain)
    UNEXPECTED(GetCurrentAppDomainId)
    UNEXPECTED(ExecuteApplication)
    virtual HRESULT STDMETHODCALLTYPE ExecuteInDefaultAppDomain(
        LPCWSTR assemblyPath, LPCWSTR typeName, LPCWSTR methodName, LPCWSTR, DWORD* result) {
        const wchar_t* fileName = std::wcsrchr(assemblyPath, L'\\');
        hasStartedAgent = fileName != nullptr && std::wcscmp(fileName, L"\\Haste.Agent.dll") == 0
            && std::wcscmp(typeName, L"Haste.Agent.EntryPoint") == 0 && std::wcscmp(methodName, L"Start") == 0;
        *result = 0;
        return S_OK;
    }
} runtimeHost;

struct FakeRuntimeInfo : FakeUnknown {
    UNEXPECTED(GetVersionString)
    UNEXPECTED(GetRuntimeDirectory)
    UNEXPECTED(IsLoaded)
    UNEXPECTED(LoadErrorString)
    UNEXPECTED(LoadLibrarySlot)
    UNEXPECTED(GetProcAddressSlot)
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFCLSID, REFIID, void** instance) {
        *instance = &runtimeHost;
        return S_OK;
    }
} runtimeInfo;

struct FakeMetaHost : FakeUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetRuntime(LPCWSTR, REFIID, void** runtime) {
        *runtime = &runtimeInfo;
        return S_OK;
    }
} metaHost;

extern "C" __declspec(dllexport) HRESULT WINAPI CLRCreateInstance(REFCLSID, REFIID, void** instance) {
    *instance = &metaHost;
    return S_OK;
}

extern "C" __declspec(dllexport) BOOL WINAPI HasStartedAgent() {
    return hasStartedAgent;
}
