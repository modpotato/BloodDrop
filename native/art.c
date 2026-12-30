// Cache only visible public thumbnails. No account headers, user-controlled
// destination paths, redirects or media requests are allowed here.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <wchar.h>
#include <process.h>
#include <stdlib.h>

typedef struct { WCHAR file[256], path[2176]; int host; BOOL started; } Art;
static const WCHAR *hosts[]={L"i1.sndcdn.com", L"al.sndcdn.com"};
static SRWLOCK lock=SRWLOCK_INIT;
static Art pending[96];
static unsigned count;
static unsigned active;
static BOOL offline;
static WCHAR failed[128][256];
static unsigned failures;
void bd_web_wake(void);

static BOOL download(HINTERNET session, const Art *a) {
    BOOL saved=FALSE;
    DWORD status=0,n=sizeof(status),size=0,got=0;
    HINTERNET server=WinHttpConnect(session,hosts[a->host],INTERNET_DEFAULT_HTTPS_PORT,0);
    if(!server)return FALSE;
    HINTERNET get=WinHttpOpenRequest(server,L"GET",a->path,NULL,NULL,NULL,WINHTTP_FLAG_SECURE);
    DWORD flags=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION;
    const DWORD limit=2*1024*1024;
    BYTE *buffer=NULL;
    if(!get || !WinHttpSetOption(get,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof(flags)) ||
       !WinHttpSendRequest(get,NULL,0,NULL,0,0,0) || !WinHttpReceiveResponse(get,NULL) ||
       !WinHttpQueryHeaders(get,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,NULL,&status,&n,NULL)
       || status!=200 || !(buffer=malloc(limit)))goto done;
    do {
        if(size==limit || !WinHttpReadData(get,buffer+size,limit-size,&got))goto done;
        size+=got;
    } while(got);
    if(size<12 || (memcmp(buffer,"\xff\xd8\xff",3) && memcmp(buffer,"\x89PNG\r\n\x1a\n",8)))goto done;
    WCHAR temp[280];
    swprintf_s(temp,ARRAYSIZE(temp),L"%ls.%lu.tmp",a->file,GetCurrentProcessId());
    HANDLE file=CreateFileW(temp,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file!=INVALID_HANDLE_VALUE) {
        BOOL ok=WriteFile(file,buffer,size,&got,NULL) && got==size;
        CloseHandle(file);
        saved=ok && MoveFileExW(temp,a->file,MOVEFILE_REPLACE_EXISTING);
        if(!saved)DeleteFileW(temp);
    }
done:
    free(buffer);
    if(get)WinHttpCloseHandle(get);
    WinHttpCloseHandle(server);
    return saved;
}

// Retain in-flight work for de-duplication. Going offline drops the rest of
// the queue and allows the disk cache to remain usable.
void bd_art_offline(int value) {
    AcquireSRWLockExclusive(&lock);
    if(offline != (value!=0)) {
        offline=value!=0;
        if(offline) {
            unsigned busy=0;
            for(unsigned i=0;i<count;i++)if(pending[i].started)pending[busy++]=pending[i];
            count=busy;
        } else {
            ZeroMemory(failed,sizeof(failed));
            failures=0;
        }
    }
    ReleaseSRWLockExclusive(&lock);
}

static unsigned __stdcall worker(void *unused) {
    (void)unused;
    CreateDirectoryW(L".local",NULL);
    CreateDirectoryW(L".local/art",NULL);
    HINTERNET session=WinHttpOpen(L"BloodDrop/0.1",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,NULL,NULL,0);
    if(session)WinHttpSetTimeouts(session,4000,4000,4000,6000);
    for(;;) {
        AcquireSRWLockExclusive(&lock);
        unsigned next=0;
        while(next<count && pending[next].started)next++;
        if(offline || next==count) { active--; ReleaseSRWLockExclusive(&lock); break; }
        pending[next].started=TRUE;
        Art a=pending[next];
        ReleaseSRWLockExclusive(&lock);
        BOOL ok=session && download(session,&a);
        SecureZeroMemory(a.path,sizeof(a.path));
        AcquireSRWLockExclusive(&lock);
        if(!ok)wcscpy_s(failed[failures++%ARRAYSIZE(failed)],256,a.file);
        for(unsigned i=0;i<count;i++)if(!wcscmp(pending[i].file,a.file)) {
            --count;
            memmove(pending+i,pending+i+1,(count-i)*sizeof(Art));
            SecureZeroMemory(&pending[count],sizeof(Art));
            break;
        }
        ReleaseSRWLockExclusive(&lock);
        if(ok)bd_web_wake();
    }
    if(session)WinHttpCloseHandle(session);
    return 0;
}

ULONGLONG bd_mix_id(const WCHAR *url) {
    if(wcsncmp(url,L"https://al.sndcdn.com/labs-",27))return 0;
    const WCHAR *file=url+22;
    size_t stem=wcsspn(file,L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_");
    if(stem<10 || stem>155 || wcsncmp(file+stem,L".jpg?q=",7))return 0;
    const WCHAR *query=file+stem+7;
    size_t n=wcsspn(query,L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+_=/%.-");
    if(!n || n>2000 || query[n])return 0;
    ULONGLONG tag=14695981039346656037ULL;
    for(const WCHAR *p=file;*p;p++)tag=(tag^(ULONGLONG)*p)*1099511628211ULL;
    return tag;
}

BOOL bd_art(const wchar_t *url, wchar_t *local) {
    int host=!wcsncmp(url,L"https://i1.sndcdn.com/",22)?0:
             !wcsncmp(url,L"https://al.sndcdn.com/",22)?1:-1;
    if(host<0)return FALSE;
    const WCHAR *file=url+22;
    size_t len=wcslen(file), stem=wcsspn(file,L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_");
    if(host==1 && !wcsncmp(file,L"labs-",5) && !wcsncmp(file+stem,L".jpg?q=",7)) {
        // Different mixes can share a base path. Cache the bytes under a
        // short opaque name. Never use the renderer query as a file name.
        ULONGLONG tag=bd_mix_id(url);
        if(!tag)return FALSE;
        swprintf_s(local,256,L".local/art/mix-%llu.jpg",tag);
    } else {
        if(len>200 || stem<10 || (wcscmp(file+stem,L".jpg") && wcscmp(file+stem,L".png")) ||
           (wcsncmp(file,L"avatars-",8) && wcsncmp(file,L"artworks-",9) && wcsncmp(file,L"labs-",5) &&
            wcsncmp(file,L"visuals-",8) && wcsncmp(file,L"playlist-artworks-",18)))return FALSE;
        swprintf_s(local,256,L".local/art/%d-%ls",host,file);
    }
    if(GetFileAttributesW(local)!=INVALID_FILE_ATTRIBUTES)return TRUE;
    if(host==1 && !wcsncmp(file,L"labs-",5) && !wcschr(file,L'?'))return FALSE;
    AcquireSRWLockExclusive(&lock);
    if(offline)goto done;
    for(unsigned i=0;i<count;i++)if(!wcscmp(pending[i].file,local))goto done;
    for(unsigned i=0;i<ARRAYSIZE(failed);i++)if(!wcscmp(failed[i],local))goto done;
    if(count<ARRAYSIZE(pending)) {
        Art *a=&pending[count++];
        wcscpy_s(a->file,256,local);
        swprintf_s(a->path,ARRAYSIZE(a->path),L"/%ls",file);
        a->host=host;
        a->started=FALSE;
        if(active<4 && count>active) {
            HANDLE thread=(HANDLE)_beginthreadex(NULL,0,worker,NULL,0,NULL);
            if(thread) { active++; CloseHandle(thread); }
            else if(!active)count=0;
        }
    }
done:
    ReleaseSRWLockExclusive(&lock);
    return FALSE;
}
