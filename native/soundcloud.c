// Optional developer API access. Web sign-ins have a different session
// boundary and never fall through to this process-level credential.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <wchar.h>
#include <process.h>
#include <objbase.h>
#include <stdio.h>

#define LIMIT (2u * 1024 * 1024)
static struct {
    HANDLE thread;
    WCHAR path[2048];
    WCHAR auth[4096];
    const WCHAR *method;
    BYTE payload[16384];
    DWORD sent;
    BOOL verify;
    HANDLE file;
    DWORD file_size;
    char end[112];
    volatile LONG progress;
    unsigned char body[LIMIT];
    DWORD size;
} request;

HANDLE bd_open_upload(unsigned long long key,unsigned long long account,DWORD *size,WCHAR *ext);

static BOOL transmit(HINTERNET req,const void *data,DWORD size) {
    DWORD wrote=0;
    while(size) {
        if(!WinHttpWriteData(req,data,size,&wrote) || !wrote)return FALSE;
        data=(const BYTE*)data+wrote;
        size-=wrote;
    }
    return TRUE;
}

static BOOL send_body(HINTERNET req) {
    if(!request.file)return WinHttpSendRequest(req,request.auth,(DWORD)-1,
        request.sent?request.payload:NULL,request.sent,request.sent,0);
    DWORD count=0,written=0,tail=(DWORD)strlen(request.end);
    BYTE block[128*1024];
    if(!WinHttpSendRequest(req,request.auth,(DWORD)-1,NULL,0,request.sent+request.file_size+tail,0) ||
       !transmit(req,request.payload,request.sent))return FALSE;
    while(written<request.file_size) {
        if(!ReadFile(request.file,block,min((DWORD)sizeof(block),request.file_size-written),&count,NULL) ||
           !count || !transmit(req,block,count))return FALSE;
        written+=count;
        InterlockedExchange(&request.progress,(LONG)((UINT64)written*100/request.file_size));
    }
    return transmit(req,request.end,tail);
}

int bd_upload_progress(void) { return InterlockedCompareExchange(&request.progress,0,0); }

static unsigned __stdcall fetch(void *unused) {
    (void)unused;
    DWORD code=0, length=sizeof(code), received;
    HINTERNET api=NULL, get=NULL;
    HINTERNET session=WinHttpOpen(L"BloodDrop/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if(!session) goto done;
    WinHttpSetTimeouts(session,5000,5000,5000,10000);
    api=WinHttpConnect(session,L"api.soundcloud.com",INTERNET_DEFAULT_HTTPS_PORT,0);
    if(!api) goto done;
    get=WinHttpOpenRequest(api,request.method,request.path,NULL,WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE);
    if(!get) goto done;
    DWORD disable=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION;
    if(!WinHttpSetOption(get,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable))) goto done;
    if(!send_body(get) ||
       !WinHttpReceiveResponse(get,NULL) ||
       !WinHttpQueryHeaders(get,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX,&code,&length,WINHTTP_NO_HEADER_INDEX)) goto done;
    if(code!=200 && code!=201) goto done;
    for(;;) {
        if(request.size==LIMIT ||
           !WinHttpReadData(get,request.body+request.size,LIMIT-request.size,&received)) {
            code=0;
            break;
        }
        if(!received) break;
        request.size+=received;
    }
done:
    if(get) WinHttpCloseHandle(get);
    if(api) WinHttpCloseHandle(api);
    if(session) WinHttpCloseHandle(session);
    if(request.file) { CloseHandle(request.file); request.file=NULL; }
    SecureZeroMemory(request.payload,sizeof(request.payload));
    request.sent=0;
    if(!request.verify || code!=200)SecureZeroMemory(request.auth,sizeof(request.auth));
    return code;
}

int bd_cloud_ready(void) {
    return GetEnvironmentVariableW(L"BLOODDROP_ACCESS_TOKEN",NULL,0)>1;
}

static const wchar_t *const paths[]={
    L"", L"/me/feed/tracks?limit=50&linked_partitioning=true", L"/me/likes/tracks?limit=50&linked_partitioning=true",
    L"/me/recently-played/tracks?limit=50&linked_partitioning=true",
    L"/tracks?limit=50&linked_partitioning=true&q=",L"/me",L"/me"
};

int bd_fetch(int kind, const wchar_t *encoded) {
    if(request.thread) return 0;
    request.method=L"GET";
    request.verify=kind==6;
    SecureZeroMemory(request.auth,sizeof(request.auth));
    if(kind!=5 && kind!=6) return 0;
    wcscpy_s(request.path,ARRAYSIZE(request.path),paths[kind]);
    (void)encoded;
    static const wchar_t prefix[]=L"Accept: application/json\r\nContent-Type: application/json; charset=utf-8\r\nAuthorization: OAuth ";
    wcscpy_s(request.auth,ARRAYSIZE(request.auth),prefix);
    wchar_t *token=request.auth+ARRAYSIZE(prefix)-1;
    const DWORD maxlen=ARRAYSIZE(request.auth)-ARRAYSIZE(prefix);
    DWORD n=GetEnvironmentVariableW(L"BLOODDROP_ACCESS_TOKEN",token,maxlen);
    if(!n||n>=maxlen||wcspbrk(token,L"\r\n \t")) {
        SecureZeroMemory(request.auth,sizeof(request.auth));
        return 0;
    }
    request.size=0;
    request.thread=(HANDLE)_beginthreadex(NULL,0,fetch,NULL,0,NULL);
    if(!request.thread) SecureZeroMemory(request.auth,sizeof(request.auth));
    return request.thread!=NULL;
}

// The token retained for one verified operation is the same one that called
// /me. The caller consumes this grant or explicitly discards it (op=0).
int bd_api_submit(int op,unsigned long long id,const BYTE *data,size_t len) {
    if(request.thread || !request.verify || !request.auth[0])return 0;
    request.verify=FALSE;
    if(op>=21 && op<=23 && id) {
        wcscpy_s(request.path,ARRAYSIZE(request.path),paths[op-20]);
        // Never replay a server-provided URL or arbitrary query parameters.
        if(len) {
            if(!data || len<9 || len>513 ||
               (memcmp(data,"&offset=",8) && memcmp(data,"&cursor=",8)))goto fail;
            size_t base=wcslen(request.path);
            if(base+len>=ARRAYSIZE(request.path))goto fail;
            for(size_t i=0;i<len;i++) {
                BYTE b=data[i];
                if(i>=8 && !((b>='0'&&b<='9')||(b>='a'&&b<='z')||(b>='A'&&b<='Z')||
                    (b && strchr("%+-.:=_~",b))))goto fail;
                request.path[base+i]=b;
            }
            request.path[base+len]=0;
        }
        request.method=L"GET";
        request.size=0;
        request.thread=(HANDLE)_beginthreadex(NULL,0,fetch,NULL,0,NULL);
        if(request.thread)return 1;
        goto fail;
    }
    if(!id || op<1 || op>7 || len>sizeof(request.payload) || ((op==3)!=(len!=0)))goto fail;
    const WCHAR *route=op<=2?L"/likes/tracks/soundcloud:tracks:%llu":
        op==3?L"/tracks/soundcloud:tracks:%llu/comments":
        op<=5?L"/me/followings/soundcloud:users:%llu":L"/reposts/tracks/soundcloud:tracks:%llu";
    swprintf_s(request.path,ARRAYSIZE(request.path),route,id);
    request.method=op==2||op==5||op==7?L"DELETE":op==4?L"PUT":L"POST";
    if(len)memcpy(request.payload,data,len);
    request.sent=(DWORD)len;
    request.size=0;
    request.thread=(HANDLE)_beginthreadex(NULL,0,fetch,NULL,0,NULL);
    if(request.thread)return 1;
fail:
    SecureZeroMemory(request.payload,sizeof(request.payload));
    request.sent=0;
    SecureZeroMemory(request.auth,sizeof(request.auth));
    return 0;
}

// Consume exactly one verified developer grant for a streamed multipart upload.
int bd_api_upload(unsigned long long key,unsigned long long owner,const WCHAR *title,
                  const WCHAR *genre,const WCHAR *description,int hidden) {
    if(request.thread || !request.verify || !request.auth[0])return 0;
    request.verify=FALSE;
    WCHAR ext[8],boundary[64],header[4096];
    GUID guid;
    const WCHAR *token=wcsstr(request.auth,L"Authorization: OAuth ");
    if(!token || wcslen(token)+150>=ARRAYSIZE(header) || !title || !*title || !genre || !description ||
       wcslen(title)>200 || wcslen(genre)>200 || wcslen(description)>1000 ||
       FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(&guid,boundary,ARRAYSIZE(boundary)))goto fail;
    boundary[37]=0;
    WCHAR *b=boundary+1;
    if(swprintf_s(header,ARRAYSIZE(header),
        L"Accept: application/json\r\nContent-Type: multipart/form-data; boundary=%ls\r\n%ls",b,token)<0)goto fail;
    wcscpy_s(request.auth,ARRAYSIZE(request.auth),header);
    SecureZeroMemory(header,sizeof(header));
    request.file=bd_open_upload(key,owner,&request.file_size,ext);
    if(request.file==INVALID_HANDLE_VALUE) { request.file=NULL; goto fail; }
    WCHAR head[4096];
    int chars=swprintf_s(head,ARRAYSIZE(head),
        L"--%ls\r\nContent-Disposition: form-data; name=\"track[title]\"\r\n\r\n%ls\r\n"
        L"--%ls\r\nContent-Disposition: form-data; name=\"track[sharing]\"\r\n\r\n%ls\r\n"
        L"--%ls\r\nContent-Disposition: form-data; name=\"track[genre]\"\r\n\r\n%ls\r\n"
        L"--%ls\r\nContent-Disposition: form-data; name=\"track[description]\"\r\n\r\n%ls\r\n"
        L"--%ls\r\nContent-Disposition: form-data; name=\"track[asset_data]\"; filename=\"track%ls\"\r\nContent-Type: application/octet-stream\r\n\r\n",
        b,title,b,hidden?L"private":L"public",b,genre,b,description,b,ext);
    if(chars<=0 || sprintf_s(request.end,sizeof(request.end),"\r\n--%ls--\r\n",b)<0)goto fail;
    request.sent=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,head,chars,(char*)request.payload,
                                     sizeof(request.payload),NULL,NULL);
    if(!request.sent || !request.file_size || request.file_size>0xffff0000u)goto fail;
    request.method=L"POST";
    wcscpy_s(request.path,ARRAYSIZE(request.path),L"/tracks");
    request.size=0;
    InterlockedExchange(&request.progress,0);
    request.thread=(HANDLE)_beginthreadex(NULL,0,fetch,NULL,0,NULL);
    if(request.thread)return 1;
fail:
    SecureZeroMemory(header,sizeof(header));
    SecureZeroMemory(request.auth,sizeof(request.auth));
    SecureZeroMemory(request.payload,sizeof(request.payload));
    request.sent=0;
    if(request.file) { CloseHandle(request.file); request.file=NULL; }
    return 0;
}

// 0 pending, positive HTTP status with response length, -1 transport failure.
int bd_response(unsigned char *dst,size_t capacity,int *size) {
    if(!request.thread) return -1;
    if(WaitForSingleObject(request.thread,0)==WAIT_TIMEOUT) return 0;
    DWORD code=0;
    GetExitCodeThread(request.thread,&code);
    CloseHandle(request.thread);
    request.thread=NULL;
    if((code==200 || code==201) && request.size<=capacity) {
        memcpy(dst,request.body,request.size);
        *size=(int)request.size;
    }
    SecureZeroMemory(request.body,request.size);
    return code ? (int)code : -1;
}
