// The only upload source is a single local audio file chosen in the dialog.
// A browser task has no file path, file picker or general file access.
#include <commdlg.h>
#include <shlwapi.h>

static struct {
    Key profile, owner;
    WCHAR path[32768];
    BY_HANDLE_FILE_INFORMATION info;
} picked;

void bd_discard_upload(void) {
    SecureZeroMemory(&picked,sizeof(picked));
}

static BOOL supported_audio(const WCHAR *path) {
    const WCHAR *ext=wcsrchr(path,L'.');
    static const WCHAR *types[]={L".wav",L".mp3",L".flac",L".aif",L".aiff",L".ogg",L".m4a",L".aac",L".wma"};
    if(!ext || path[1]!=L':' || path[2]!=L'\\' || wcschr(path+2,L':'))return FALSE;
    for(unsigned i=0;i<ARRAYSIZE(types);i++)if(!_wcsicmp(types[i],ext))return TRUE;
    return FALSE;
}

int bd_select_upload(Key key, Key account, WCHAR *name, int capacity, Key *size) {
    if(!key || !account || !name || !size || capacity<2)return -1;
    WCHAR path[32768]={0};
    OPENFILENAMEW picker={0};
    picker.lStructSize=sizeof(picker);
    picker.hwndOwner=bd_window();
    picker.lpstrTitle=L"Choose audio to upload to SoundCloud";
    picker.lpstrFilter=L"Audio files\0*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a;*.aac;*.wma\0";
    picker.lpstrFile=path;
    picker.nMaxFile=ARRAYSIZE(path);
    picker.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER|OFN_DONTADDTORECENT;
    if(!GetOpenFileNameW(&picker))return 0;
    if(!supported_audio(path))return -1;
    const WCHAR *file=wcsrchr(path,L'\\');
    if(!file || !*++file || wcslen(file)>=(size_t)capacity)return -1;
    HANDLE handle=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(handle==INVALID_HANDLE_VALUE)return -1;
    BY_HANDLE_FILE_INFORMATION info;
    BOOL ok=GetFileType(handle)==FILE_TYPE_DISK && GetFileInformationByHandle(handle,&info);
    CloseHandle(handle);
    if(!ok || info.nFileSizeHigh || !info.nFileSizeLow || info.nFileSizeLow>0xffff0000u)return -1;
    picked.profile=key;
    picked.owner=account;
    wcscpy_s(picked.path,ARRAYSIZE(picked.path),path);
    picked.info=info;
    wcscpy_s(name,(size_t)capacity,file);
    *size=info.nFileSizeLow;
    return (int)wcslen(file);
}

// Re-open without sharing writes, then compare the file ID, size and time
// with the user's selection. A renamed or changed file needs a new choice.
HANDLE bd_open_upload(Key key,Key account,DWORD *size,WCHAR *ext) {
    if(!key || !account || key!=picked.profile || account!=picked.owner || !supported_audio(picked.path))
        return INVALID_HANDLE_VALUE;
    HANDLE h=CreateFileW(picked.path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,NULL);
    if(h==INVALID_HANDLE_VALUE)return h;
    BY_HANDLE_FILE_INFORMATION actual;
    if(!GetFileInformationByHandle(h,&actual) || actual.dwVolumeSerialNumber!=picked.info.dwVolumeSerialNumber ||
        actual.nFileIndexHigh!=picked.info.nFileIndexHigh || actual.nFileIndexLow!=picked.info.nFileIndexLow ||
        actual.nFileSizeHigh || actual.nFileSizeLow!=picked.info.nFileSizeLow ||
        CompareFileTime(&actual.ftLastWriteTime,&picked.info.ftLastWriteTime)) {
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }
    *size=actual.nFileSizeLow;
    wcscpy_s(ext,8,wcsrchr(picked.path,L'.'));
    return h;
}

// A one-shot response is enabled only by the native Publish button. The
// script asks for it after checking both SoundCloud account identities.
// Only this controller and its current per-request nonce can claim it.
static ICoreWebView2Environment *upload_env;
static HRESULT STDMETHODCALLTYPE upload_file_invoke(ICoreWebView2WebResourceRequestedEventHandler *self,
    ICoreWebView2 *sender,ICoreWebView2WebResourceRequestedEventArgs *args) {
    (void)self;
    if(sender!=browser || !window || mode!=15 || !upload_env || !social.upload || !social.sent ||
       social.status || !social.correlation[0])return S_OK;
    ICoreWebView2WebResourceRequest *req=NULL;
    ICoreWebView2WebResourceResponse *reply=NULL;
    IStream *body=NULL;
    LPWSTR uri=NULL, method=NULL, source=NULL;
    WCHAR expected[140], ext[8], headers[320];
    DWORD length=0;
    HANDLE file=INVALID_HANDLE_VALUE;
    // StringFromGUID2 returns a GUID in braces. Use just the hex and dashes.
    swprintf_s(expected,ARRAYSIZE(expected),L"https://soundcloud.com/__blooddrop_upload__/%.36ls",social.correlation+1);
    if(FAILED(args->lpVtbl->get_Request(args,&req)) || !req || FAILED(req->lpVtbl->get_Uri(req,&uri)) ||
       !uri || wcscmp(uri,expected) || FAILED(req->lpVtbl->get_Method(req,&method)) || !method ||
       wcscmp(method,L"GET") || FAILED(sender->lpVtbl->get_Source(sender,&source)) || !source ||
       wcsncmp(source,L"https://soundcloud.com/",23))goto done;
    social.upload=FALSE;
    file=bd_open_upload(profile,owner,&length,ext);
    if(file!=INVALID_HANDLE_VALUE && SUCCEEDED(SHCreateStreamOnFileEx(picked.path,
        STGM_READ|STGM_SHARE_DENY_WRITE,FILE_ATTRIBUTE_NORMAL,FALSE,NULL,&body))) {
        swprintf_s(headers,ARRAYSIZE(headers),L"Content-Type: application/octet-stream\r\nContent-Length: %lu\r\nCache-Control: no-store\r\nX-BloodDrop-Audio: %ls\r\n",length,ext);
        upload_env->lpVtbl->CreateWebResourceResponse(upload_env,body,200,L"OK",headers,&reply);
    }
    if(!reply)upload_env->lpVtbl->CreateWebResourceResponse(upload_env,NULL,412,L"File changed",L"Cache-Control: no-store",&reply);
    if(reply)args->lpVtbl->put_Response(args,reply);
done:
    if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
    if(reply)reply->lpVtbl->Release(reply);
    if(body)body->lpVtbl->Release(body);
    if(req)req->lpVtbl->Release(req);
    CoTaskMemFree(uri);
    CoTaskMemFree(method);
    CoTaskMemFree(source);
    return S_OK;
}
HANDLER(ICoreWebView2WebResourceRequestedEventHandler,upload_file,
    ID(0xab00b74c,0x15f1,0x4646,0x80,0xe8,0xe7,0x63,0x41,0xd2,0x5d,0x71));
