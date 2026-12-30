// Anonymous catalog reads. Each slot coalesces rapid page changes and has
// its own generation, so a late response can never land on the next account.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <winhttp.h>
#include <process.h>
#include <stdlib.h>
#include <wchar.h>

void bd_web_wake(void);
typedef unsigned long long Ticket;
typedef struct {
    Ticket ticket;
    BOOL active;
    WCHAR url[1536];
    BYTE *body;
    int size;
} Slot;
static Slot slots[32];
static SRWLOCK lock=SRWLOCK_INIT;
static Ticket serial;

static int read_public(const WCHAR *url, BYTE **body) {
    const WCHAR *host=NULL, *path=NULL;
    const WCHAR *hosts[]={L"soundcloud.com",L"api-v2.soundcloud.com",L"wave.sndcdn.com"};
    if(wcsncmp(url,L"https://",8) || wcspbrk(url,L"\\#\r\n") || wcsstr(url,L".."))return -1;
    for(unsigned i=0;i<ARRAYSIZE(hosts);i++) {
        size_t n=wcslen(hosts[i]);
        if(!wcsncmp(url+8,hosts[i],n) && url[8+n]==L'/') {
            host=hosts[i]; path=url+8+n; break;
        }
    }
    if(!host)return -1;
    int result=-1;
    HINTERNET session=WinHttpOpen(L"BloodDrop/0.1",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,NULL,NULL,0);
    if(!session)return -1;
    WinHttpSetTimeouts(session,4000,4000,4000,6500);
    HINTERNET site=WinHttpConnect(session,host,INTERNET_DEFAULT_HTTPS_PORT,0);
    HINTERNET req=site?WinHttpOpenRequest(site,L"GET",path,NULL,NULL,NULL,WINHTTP_FLAG_SECURE):NULL;
    DWORD flags=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_COOKIES;
    DWORD status=0,n=sizeof(status),got=0,len=0;
    const DWORD limit=4*1024*1024;
    BYTE *data=NULL;
    if(!req || !WinHttpSetOption(req,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof(flags)) ||
       !WinHttpSendRequest(req,NULL,0,NULL,0,0,0) || !WinHttpReceiveResponse(req,NULL) ||
       !WinHttpQueryHeaders(req,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,NULL,&status,&n,NULL) ||
       status!=200 || !(data=malloc(limit)))goto done;
    do {
        if(len==limit || !WinHttpReadData(req,data+len,limit-len,&got))goto done;
        len+=got;
    } while(got);
    if(len) { *body=data; result=(int)len; data=NULL; }
done:
    free(data);
    if(req)WinHttpCloseHandle(req);
    if(site)WinHttpCloseHandle(site);
    WinHttpCloseHandle(session);
    return result;
}

static unsigned __stdcall worker(void *ctx) {
    Slot *s=ctx;
    AcquireSRWLockExclusive(&lock);
    for(;;) {
        if(!s->url[0])break;
        WCHAR url[ARRAYSIZE(s->url)];
        wcscpy_s(url,ARRAYSIZE(url),s->url);
        s->url[0]=0;
        Ticket ticket=s->ticket;
        ReleaseSRWLockExclusive(&lock);
        BYTE *body=NULL;
        int size=read_public(url,&body);
        AcquireSRWLockExclusive(&lock);
        if(ticket!=s->ticket) { free(body); continue; }
        s->body=body;
        s->size=size;
        break;
    }
    s->active=FALSE;
    ReleaseSRWLockExclusive(&lock);
    bd_web_wake();
    return 0;
}

Ticket bd_catalog_start(int slot,const WCHAR *url) {
    if((unsigned)slot>=ARRAYSIZE(slots))return 0;
    Slot *s=&slots[slot];
    AcquireSRWLockExclusive(&lock);
    Ticket ticket=s->ticket=++serial;
    free(s->body); s->body=NULL; s->size=0; s->url[0]=0;
    if(!*url || wcslen(url)>=ARRAYSIZE(s->url))s->size=-1;
    else {
        wcscpy_s(s->url,ARRAYSIZE(s->url),url);
        if(!s->active) {
            HANDLE thread=(HANDLE)_beginthreadex(NULL,0,worker,s,0,NULL);
            if(thread) { s->active=TRUE; CloseHandle(thread); }
            else s->size=-1;
        }
    }
    ReleaseSRWLockExclusive(&lock);
    return ticket;
}

// A zero-length destination polls, a sufficiently large one consumes.
int bd_catalog_read(int slot,Ticket ticket,BYTE *dest,size_t capacity) {
    if((unsigned)slot>=ARRAYSIZE(slots))return -1;
    Slot *s=&slots[slot];
    AcquireSRWLockExclusive(&lock);
    int size=s->ticket==ticket?s->size:-1;
    if(size>0 && capacity>=(size_t)size) {
        memcpy(dest,s->body,size);
        free(s->body); s->body=NULL; s->size=-1;
    }
    ReleaseSRWLockExclusive(&lock);
    return size;
}

int bd_days_ago(const WCHAR *iso) {
    SYSTEMTIME st={0};
    if(swscanf_s(iso,L"%4hu-%2hu-%2hu",&st.wYear,&st.wMonth,&st.wDay)!=3)return -1;
    FILETIME then,now;
    if(!SystemTimeToFileTime(&st,&then))return -1;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER a,b;
    a.LowPart=then.dwLowDateTime; a.HighPart=then.dwHighDateTime;
    b.LowPart=now.dwLowDateTime; b.HighPart=now.dwHighDateTime;
    return b.QuadPart<a.QuadPart?0:(int)((b.QuadPart-a.QuadPart)/864000000000ULL);
}

HWND bd_window(void);
// Links come from other people's text, so only web addresses reach the shell.
int bd_open_link(const WCHAR *url) {
    if(wcsncmp(url,L"https://",8) && wcsncmp(url,L"http://",7))return 0;
    for(const WCHAR *c=url;*c;c++) if(*c<=32 || *c==L'"') return 0;
    return (INT_PTR)ShellExecuteW(bd_window(),L"open",url,NULL,NULL,SW_SHOWNORMAL)>32;
}

int bd_copy_link(const WCHAR *url) {
    if(!OpenClipboard(bd_window()))return 0;
    size_t n=(wcslen(url)+1)*sizeof(WCHAR);
    HGLOBAL block=GlobalAlloc(GMEM_MOVEABLE,n);
    void *buf=block?GlobalLock(block):NULL;
    BOOL ok=FALSE;
    if(buf) {
        memcpy(buf,url,n);
        GlobalUnlock(block);
        ok=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,block);
    }
    if(!ok && block)GlobalFree(block);
    CloseClipboard();
    return ok;
}
