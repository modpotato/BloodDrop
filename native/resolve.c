// Metadata requests only. Never download audio in the resolver, copy browser
// credentials, or forward the optional API access token across redirects.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <stdlib.h>
#include <process.h>
#include <wchar.h>

#define LIMIT (2*1024*1024)
typedef struct {
    unsigned serial;
    int kind, status;
    WCHAR path[8192];
    DWORD size;
    BYTE body[];
} Request;

static SRWLOCK lock=SRWLOCK_INIT;
static Request *complete;
static unsigned generation;
static unsigned active;

static void dispose(Request *r) {
    if(r) { SecureZeroMemory(r,sizeof(*r)+r->size); free(r); }
}

static unsigned __stdcall get_metadata(void *arg) {
    Request *r=arg;
    DWORD code=0,n=sizeof(code),got;
    HINTERNET server=NULL,get=NULL;
    WCHAR auth[4096]=L"Authorization: OAuth ";
    const WCHAR *host=r->kind==1?L"soundcloud.com":r->kind==2?L"api-v2.soundcloud.com":L"api.soundcloud.com";
    HINTERNET session=WinHttpOpen(L"BloodDrop/0.1",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,NULL,NULL,0);
    if(!session)goto done;
    WinHttpSetTimeouts(session,5000,5000,5000,9000);
    server=WinHttpConnect(session,host,INTERNET_DEFAULT_HTTPS_PORT,0);
    if(!server)goto done;
    get=WinHttpOpenRequest(server,L"GET",r->path,NULL,NULL,NULL,WINHTTP_FLAG_SECURE);
    DWORD disable=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION;
    if(!get || !WinHttpSetOption(get,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)))goto done;
    if(r->kind==3) {
        WCHAR *token=auth+wcslen(auth);
        DWORD capacity=(DWORD)(ARRAYSIZE(auth)-wcslen(auth));
        DWORD length=GetEnvironmentVariableW(L"BLOODDROP_ACCESS_TOKEN",token,capacity);
        if(!length || length>=capacity || wcspbrk(token,L"\r\n \t"))goto done;
        if(!WinHttpAddRequestHeaders(get,auth,(DWORD)-1,WINHTTP_ADDREQ_FLAG_ADD))goto done;
    }
    if(!WinHttpSendRequest(get,r->kind==1?L"Accept: text/html":L"Accept: application/json",(DWORD)-1,NULL,0,0,0) ||
       !WinHttpReceiveResponse(get,NULL) ||
       !WinHttpQueryHeaders(get,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,NULL,&code,&n,NULL))goto done;
    r->status=(int)code;
    if(code!=200)goto done;
    WCHAR mime[128];
    n=sizeof(mime);
    if(!WinHttpQueryHeaders(get,WINHTTP_QUERY_CONTENT_TYPE,NULL,mime,&n,NULL) ||
       (r->kind==1?_wcsnicmp(mime,L"text/html",9):_wcsnicmp(mime,L"application/json",16))) {
        r->status=-1;
        goto done;
    }
    do {
        if(r->size==LIMIT || !WinHttpReadData(get,r->body+r->size,LIMIT-r->size,&got)) {
            r->status=-1;
            break;
        }
        r->size+=got;
    } while(got);
done:
    SecureZeroMemory(auth,sizeof(auth));
    SecureZeroMemory(r->path,sizeof(r->path));
    if(get)WinHttpCloseHandle(get);
    if(server)WinHttpCloseHandle(server);
    if(session)WinHttpCloseHandle(session);
    AcquireSRWLockExclusive(&lock);
    active--;
    if(r->serial==generation) { complete=r; r=NULL; }
    ReleaseSRWLockExclusive(&lock);
    dispose(r);
    return 0;
}

void bd_resolve_cancel(void) {
    AcquireSRWLockExclusive(&lock);
    generation++;
    Request *old=complete;
    complete=NULL;
    ReleaseSRWLockExclusive(&lock);
    dispose(old);
}

// Return the selected stage. Each new track invalidates the previous result.
int bd_resolve(int stage,unsigned long long id,const WCHAR *url) {
    bd_resolve_cancel();
    if((stage<1 || stage>3) || !url || !id)return 0;
    const WCHAR *base=stage!=2?L"https://soundcloud.com/":L"https://api-v2.soundcloud.com/media/";
    if(wcsncmp(url,base,wcslen(base)) || wcslen(url)>8191 || wcspbrk(url,L"\\ \t\r\n#"))return 0;
    Request *r=calloc(1,sizeof(*r)+LIMIT);
    if(!r)return 0;
    if(stage==3) {
        swprintf_s(r->path,ARRAYSIZE(r->path),L"/tracks/soundcloud:tracks:%llu/streams",id);
    } else wcscpy_s(r->path,ARRAYSIZE(r->path),wcschr(url+8,L'/'));
    r->kind=stage;
    AcquireSRWLockExclusive(&lock);
    if(active>=5) { ReleaseSRWLockExclusive(&lock); dispose(r); return 0; }
    r->serial=generation;
    active++;
    ReleaseSRWLockExclusive(&lock);
    HANDLE worker=(HANDLE)_beginthreadex(NULL,0,get_metadata,r,0,NULL);
    if(!worker) {
        AcquireSRWLockExclusive(&lock);
        active--;
        ReleaseSRWLockExclusive(&lock);
        dispose(r);
        return 0;
    }
    CloseHandle(worker);
    return stage;
}

int bd_resolve_size(void) {
    AcquireSRWLockShared(&lock);
    int size=complete?(int)complete->size+1:0;
    ReleaseSRWLockShared(&lock);
    return size;
}
int bd_resolve_read(BYTE *dest,size_t capacity,int *length) {
    AcquireSRWLockExclusive(&lock);
    Request *r=complete;
    complete=NULL;
    ReleaseSRWLockExclusive(&lock);
    if(!r)return -1;
    int status=r->status;
    *length=0;
    if(status==200 && r->size<=capacity) {
        memcpy(dest,r->body,r->size);
        *length=(int)r->size;
    }
    dispose(r);
    return status;
}
