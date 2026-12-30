#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define UNICODE
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <wchar.h>
#include "webview2/WebView2.h"

HWND bd_window(void);
float bd_scale(void);

// Static COM handlers live for the lifetime of this single-window app.
#define HANDLER(type,name,id) \
    static HRESULT STDMETHODCALLTYPE name##_query(type *self, REFIID iid, void **out) { \
        static const GUID handler_id = id; \
        if (!out) return E_POINTER; \
        *out = NULL; \
        if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&handler_id)) return E_NOINTERFACE; \
        *out = self; return S_OK; \
    } \
    static ULONG STDMETHODCALLTYPE name##_add(type *self) { (void)self; return 2; } \
    static ULONG STDMETHODCALLTYPE name##_release(type *self) { (void)self; return 1; } \
    static type##Vtbl name##_methods = {name##_query,name##_add,name##_release,name##_invoke}; \
    static type name = {&name##_methods}
#define ID(a,b,c,...) {a,b,c,{__VA_ARGS__}}


typedef HRESULT (STDAPICALLTYPE *Create)(PCWSTR,PCWSTR,ICoreWebView2EnvironmentOptions*,
        ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
static Create browser_loader(void) {
    static Create create;
    if (create) return create;
    WCHAR path[32768];
    DWORD len=GetModuleFileNameW(NULL,path,ARRAYSIZE(path));
    if (!len || len+64>=ARRAYSIZE(path)) return NULL;
    WCHAR *suffix=wcsrchr(path,L'\\');
    if (!suffix) return NULL;
    wcscpy_s(suffix,64,L"\\native\\webview2\\WebView2Loader.dll");
    HMODULE loader=LoadLibraryExW(path,NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!loader) return NULL;
    FARPROC address=GetProcAddress(loader,"CreateCoreWebView2EnvironmentWithOptions");
    memcpy(&create,&address,sizeof(create));
    return create;
}
