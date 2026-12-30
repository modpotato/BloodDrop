// One SoundCloud controller at a time, with a separate WebView2 data
// directory per account. The browser handles the sign-in and its persistence.
// Native code never receives the form, session cookie or auth header.
#include "browser.h"
#include <time.h>
#include <stdlib.h>
#include <dwmapi.h>

typedef unsigned long long Key;
static const GUID view2 = {0x9e8f0cf8,0xe670,0x4b5e,{0xb2,0xbc,0x73,0xe0,0x61,0xe3,0x18,0x4c}};
static HWND window, field;
static ICoreWebView2Controller *controller;
static ICoreWebView2 *browser;
static BOOL starting;
static Key profile;
static unsigned generation;
static WCHAR target[2048], folder[32768];
static int mode;
static Key owner;
static const WCHAR *const paths[]={L"/signin",L"/feed",L"/you/likes",L"/you/history",L"/search/sounds?q=",L"/discover",L"/settings/account"};
// Public search and collection views never borrow a signed-in profile.
#define GUEST (~(Key)0)
void bd_web_wake(void);
static void deliver(int kind,BYTE *data,ULONG size);
#define MAX_BODY (4u*1024*1024)
#include "social.inc"
#include "upload.inc"

Key bd_new_profile(void) {
    GUID id;
    Key key=0;
    if(SUCCEEDED(CoCreateGuid(&id)))memcpy(&key,&id,sizeof(key));
    return key;
}

typedef struct {
    Key key;
    int kind;
    ULONG size;
    BYTE *data;
} Message;
static Message queue[24];
static unsigned count;

static void deliver(int kind,BYTE *data,ULONG size) {
    if(count<ARRAYSIZE(queue)) {
        queue[count++]=(Message){profile,kind,size,data};
        bd_web_wake();
    } else if(data) { SecureZeroMemory(data,size); free(data); }
}
int bd_web_pending(void) { return count ? (int)queue[0].size+1 : 0; }
int bd_web_take(BYTE *dest,size_t capacity,Key *key,int *size) {
    if(!count) return 0;
    Message m=queue[0];
    memmove(queue,queue+1,--count*sizeof(Message));
    *key=m.key;
    *size=0;
    if(m.data) {
        if(capacity>=m.size) { memcpy(dest,m.data,m.size); *size=(int)m.size; }
        SecureZeroMemory(m.data,m.size);
        free(m.data);
    }
    if(count) bd_web_wake();
    return m.kind;
}

typedef ICoreWebView2WebResourceResponseViewGetContentCompletedHandler Reader;
typedef struct { Reader base; LONG refs; unsigned gen; int kind; } ReadTask;
static HRESULT STDMETHODCALLTYPE read_query(Reader *self,REFIID id,void **out) {
    static const GUID iid={0x875738e1,0x9fa2,0x40e3,{0x8b,0x74,0x2e,0x89,0x72,0xdd,0x6f,0xe7}};
    *out=NULL;
    if(!IsEqualIID(id,&IID_IUnknown) && !IsEqualIID(id,&iid))return E_NOINTERFACE;
    *out=self;
    self->lpVtbl->AddRef(self);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE read_add(Reader *self) { return InterlockedIncrement(&((ReadTask*)self)->refs); }
static ULONG STDMETHODCALLTYPE read_release(Reader *self) {
    LONG refs=InterlockedDecrement(&((ReadTask*)self)->refs);
    if(!refs)free(self);
    return refs;
}
static HRESULT STDMETHODCALLTYPE read_invoke(Reader *self,HRESULT hr,IStream *stream) {
    ReadTask *task=(ReadTask*)self;
    if(FAILED(hr)||!stream||task->gen!=generation||!window) return S_OK;
    ULONG used=0, got=0, limit=task->kind==5 ? 131072 : MAX_BODY;
    BYTE *buf=malloc(limit);
    if(!buf)return E_OUTOFMEMORY;
    do {
        hr=stream->lpVtbl->Read(stream,buf+used,limit-used,&got);
        used+=got;
    } while (hr==S_OK && got && used<limit);
    if(SUCCEEDED(hr) && used && used<limit) deliver(task->kind,buf,used);
    else { SecureZeroMemory(buf,used); free(buf); }
    return S_OK;
}
static ICoreWebView2WebResourceResponseViewGetContentCompletedHandlerVtbl reader_vtbl={
    read_query,read_add,read_release,read_invoke
};

// Restrict observation to identity and music collections loaded by the
// requested SoundCloud page. Never inspect request headers or POST bodies.
static BOOL like_list(const WCHAR *path) {
    return !wcscmp(path,L"/track_likes") || !wcscmp(path,L"/likes");
}

static int classify(WCHAR *url) {
    const WCHAR base[]=L"https://api-v2.soundcloud.com/";
    if(wcsncmp(url,base,ARRAYSIZE(base)-1))return 0;
    WCHAR *path=url+ARRAYSIZE(base)-1;
    path[wcscspn(path,L"?#")]=0;
    if(mode==4)return !wcscmp(path,L"search/tracks")||!wcscmp(path,L"search") ? 4 : 0;
    if(mode==13 || mode==14) {
        if(profile!=GUEST || wcsncmp(path,L"users/",6))return 0;
        const WCHAR *id=path+6;
        if(!wcsncmp(id,L"soundcloud:users:",17))id+=17;
        size_t n=wcsspn(id,L"0123456789");
        return n && (mode==13 ? !wcscmp(id+n,L"/tracks") : like_list(id+n)) ? mode : 0;
    }
    if(mode==11) {
        if(!wcscmp(path,L"tracks"))return 11;
        if(!wcsncmp(path,L"system-playlists/",17)||!wcsncmp(path,L"playlists/",10)||!wcscmp(path,L"resolve"))return 12;
        return 0;
    }
    if(mode<0||mode==10||mode==15||profile==GUEST)return 0;
    if(!wcscmp(path,L"me"))return 5;
    if(mode==5||mode==6||mode==7)return 0;
    if(!wcscmp(path,L"me/track_likes/ids"))return 16;
    if(!wcscmp(path,L"me/track_reposts/ids"))return 17;
    if(!wcscmp(path,L"me/playlist_likes/ids"))return 18;
    if(!wcscmp(path,L"me/shortcuts/followings"))return 9;
    if(!wcscmp(path,L"me/suggested/users/who_to_follow"))return 10;
    if(!wcscmp(path,L"me/play-history/tracks"))return 3;
    if(!wcscmp(path,L"mixed-selections"))return 6;
    if((mode==1||mode==8) && (!wcscmp(path,L"stream")||!wcscmp(path,L"feed")||!wcscmp(path,L"me/stream")))return 1;
    if((mode==2||mode==8) && owner && !wcsncmp(path,L"users/",6)) {
        WCHAR *p=path+6;
        if(!wcsncmp(p,L"soundcloud:users:",17))p+=17;
        size_t n=wcsspn(p,L"0123456789");
        if(n && n<=20 && _wcstoui64(p,NULL,10)==owner && like_list(p+n))return 2;
    }
    return 0;
}
static HRESULT STDMETHODCALLTYPE response_invoke(ICoreWebView2WebResourceResponseReceivedEventHandler *self,
        ICoreWebView2 *sender, ICoreWebView2WebResourceResponseReceivedEventArgs *args) {
    (void)self;
    if(!window || !browser || sender!=browser)return S_OK;
    ICoreWebView2WebResourceRequest *request=NULL;
    ICoreWebView2WebResourceResponseView *response=NULL;
    LPWSTR method=NULL,url=NULL;
    int status=0,kind=0;
    if(SUCCEEDED(args->lpVtbl->get_Request(args,&request)) &&
       SUCCEEDED(request->lpVtbl->get_Method(request,&method)) && !wcscmp(method,L"GET") &&
       SUCCEEDED(request->lpVtbl->get_Uri(request,&url)) && (kind=classify(url)) &&
       SUCCEEDED(args->lpVtbl->get_Response(args,&response)) &&
       SUCCEEDED(response->lpVtbl->get_StatusCode(response,&status))) {
        if(status==200) {
            ReadTask *task=calloc(1,sizeof(*task));
            if(task) {
                task->base.lpVtbl=&reader_vtbl;
                task->refs=1;
                task->gen=generation;
                task->kind=kind;
                response->lpVtbl->GetContent(response,&task->base);
                read_release(&task->base);
            }
        } else if(status==429 || (status==403 && (kind==5 || mode!=8)) || (status==401 && kind==5))deliver(-status,NULL,0);
    }
    CoTaskMemFree(method);
    CoTaskMemFree(url);
    if(request)request->lpVtbl->Release(request);
    if(response)response->lpVtbl->Release(response);
    return S_OK;
}
HANDLER(ICoreWebView2WebResourceResponseReceivedEventHandler,response,
        ID(0x7de9898a,0x24f5,0x40c3,0xa2,0xde,0xd4,0xf4,0x58,0xe6,0x98,0x28));

static HRESULT STDMETHODCALLTYPE navigation_invoke(ICoreWebView2NavigationStartingEventHandler *self,
        ICoreWebView2 *sender,ICoreWebView2NavigationStartingEventArgs *args) {
    (void)self; (void)sender;
    LPWSTR uri=NULL;
    if(FAILED(args->lpVtbl->get_Uri(args,&uri)) || !uri ||
       (wcsncmp(uri,L"https://soundcloud.com/",23) && wcsncmp(uri,L"https://secure.soundcloud.com/",30))) {
        args->lpVtbl->put_Cancel(args,TRUE);
    }
    CoTaskMemFree(uri);
    return S_OK;
}
HANDLER(ICoreWebView2NavigationStartingEventHandler,navigation,
        ID(0x9adbe429,0xf36d,0x432b,0x9d,0xdc,0xf8,0x88,0x1f,0xbd,0x76,0xe3));

static void resize(void) {
    RECT r;
    if(window && controller && GetClientRect(window,&r))controller->lpVtbl->put_Bounds(controller,r);
}

// Import only an explicitly supplied, single session into a fresh profile.
// The masked field lives in Win32. Neither the page nor Blood receives it.
static BOOL import_session(ICoreWebView2_2 *v2) {
    WCHAR value[2049]={0};
    GetWindowTextW(field,value,ARRAYSIZE(value));
    WCHAR *p=value;
    if(!_wcsnicmp(p,L"OAuth ",6))p+=6;
    if(!wcsncmp(p,L"oauth_token=",12))p+=12;
    ICoreWebView2CookieManager *manager=NULL;
    ICoreWebView2Cookie *cookie=NULL;
    BOOL ok=FALSE;
    if(*p && wcsspn(p,L"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._~+/=-")==wcslen(p) &&
       SUCCEEDED(v2->lpVtbl->get_CookieManager(v2,&manager)) &&
       SUCCEEDED(manager->lpVtbl->CreateCookie(manager,L"oauth_token",p,L"soundcloud.com",L"/",&cookie)) &&
       SUCCEEDED(cookie->lpVtbl->put_IsSecure(cookie,TRUE)) &&
       SUCCEEDED(cookie->lpVtbl->put_Expires(cookie,(double)time(NULL)+30*86400)) &&
       SUCCEEDED(manager->lpVtbl->AddOrUpdateCookie(manager,cookie)))ok=TRUE;
    SecureZeroMemory(value,sizeof(value));
    SetWindowTextW(field,L"");
    if(cookie)cookie->lpVtbl->Release(cookie);
    if(manager)manager->lpVtbl->Release(manager);
    return ok;
}

static void fail_browser(void) {
    starting=FALSE;
    if(window) {deliver(-2,NULL,0); PostMessageW(window,WM_CLOSE,0,0);}
}
static HRESULT STDMETHODCALLTYPE created_invoke(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *self,
        HRESULT result,ICoreWebView2Controller *ctrl) {
    (void)self;
    starting=FALSE;
    if(!window) { if(ctrl)ctrl->lpVtbl->Close(ctrl); return S_OK; }
    ICoreWebView2_2 *v2=NULL;
    ICoreWebView2Settings *settings=NULL;
    EventRegistrationToken token;
    if(FAILED(result)||!ctrl)goto failed;
    controller=ctrl;
    ctrl->lpVtbl->AddRef(ctrl);
    if(FAILED(ctrl->lpVtbl->get_CoreWebView2(ctrl,&browser))||
       FAILED(browser->lpVtbl->QueryInterface(browser,&view2,(void **)&v2)))goto failed;
    if(SUCCEEDED(browser->lpVtbl->get_Settings(browser,&settings))) {
        settings->lpVtbl->put_AreHostObjectsAllowed(settings,FALSE);
        settings->lpVtbl->put_IsWebMessageEnabled(settings,mode==15 || mode==-1);
        settings->lpVtbl->Release(settings);
    }
    if(FAILED(browser->lpVtbl->add_NavigationStarting(browser,&navigation,&token)) ||
       FAILED(v2->lpVtbl->add_WebResourceResponseReceived(v2,&response,&token)))goto failed;
    if((mode==15 || mode==-1) && (FAILED(browser->lpVtbl->add_WebMessageReceived(browser,&receipt,&token)) ||
        FAILED(browser->lpVtbl->add_NavigationCompleted(browser,&social_ready,&token))))goto failed;
    if(mode==15 && upload_env &&
       (FAILED(browser->lpVtbl->AddWebResourceRequestedFilter(browser,L"https://soundcloud.com/__blooddrop_upload__/*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL)) ||
        FAILED(browser->lpVtbl->add_WebResourceRequested(browser,&upload_file,&token)))) {
        upload_env->lpVtbl->Release(upload_env);
        upload_env=NULL;
    }
    if(mode==7) {
        ICoreWebView2CookieManager *manager=NULL;
        if(FAILED(v2->lpVtbl->get_CookieManager(v2,&manager)))goto failed;
        HRESULT hr=manager->lpVtbl->DeleteAllCookies(manager);
        manager->lpVtbl->Release(manager);
        if(FAILED(hr))goto failed;
        v2->lpVtbl->Release(v2);
        deliver(7,NULL,0);
        PostMessageW(window,WM_CLOSE,0,0);
        return S_OK;
    }
    if(field) {
        if(!import_session(v2))goto failed;
        DestroyWindow(field);
        field=NULL;
        DestroyWindow(GetDlgItem(window,IDOK));
        // Do not wait for Discover to happen to issue a GET /me. A cached
        // or server-rendered page may never send one.
        if(!queue_site_request(L"%7B%22op%22%3A0%7D",1))goto failed;
    }
    v2->lpVtbl->Release(v2);
    v2=NULL;
    resize();
    ctrl->lpVtbl->put_IsVisible(ctrl,mode!=-1);
    if(FAILED(browser->lpVtbl->Navigate(browser,target)))goto failed;
    return S_OK;
failed:
    if(v2)v2->lpVtbl->Release(v2);
    fail_browser();
    return S_OK;
}
HANDLER(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,created,
        ID(0x6c4819f3,0xc9b7,0x4260,0x81,0x27,0xc9,0xf5,0xbd,0xe7,0xf6,0x8c));
static HRESULT STDMETHODCALLTYPE ready_invoke(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *self,
        HRESULT result,ICoreWebView2Environment *env) {
    (void)self;
    if(window && mode==15 && SUCCEEDED(result) && env) {
        upload_env=env;
        env->lpVtbl->AddRef(env);
    }
    if(!window || FAILED(result)||!env||
       FAILED(env->lpVtbl->CreateCoreWebView2Controller(env,window,&created)))fail_browser();
    return S_OK;
}
HANDLER(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,ready,
        ID(0x4e8a3389,0xc9d8,0x4bd2,0xb6,0xb5,0x12,0x4f,0xee,0x6c,0xc1,0x4d));

static void start(void) {
    Create create=browser_loader();
    starting=TRUE;
    if(!create || FAILED(create(NULL,folder,NULL,&ready)))fail_browser();
}

static LRESULT CALLBACK account_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_SIZE: resize(); return 0;
    case WM_COMMAND:
        if(LOWORD(wp)==IDOK && field && !starting && GetWindowTextLengthW(field)>0) {
            EnableWindow(field,FALSE);
            EnableWindow(GetDlgItem(hwnd,IDOK),FALSE);
            SetDlgItemTextW(hwnd,21,L" Verifying your account with SoundCloud...\n Close this window to cancel.");
            ShowWindow(field,SW_HIDE);
            ShowWindow(GetDlgItem(hwnd,IDOK),SW_HIDE);
            SetTimer(hwnd,1,35000,NULL);
            start();
        }
        return 0;
    case WM_TIMER:
        if(mode==-1 && wp==1) {
            KillTimer(hwnd,1);
            fail_browser();
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        generation++;
        social_clear();
        if(controller)controller->lpVtbl->Close(controller);
        if(browser)browser->lpVtbl->Release(browser);
        if(controller)controller->lpVtbl->Release(controller);
        if(upload_env)upload_env->lpVtbl->Release(upload_env);
        upload_env=NULL;
        controller=NULL;
        browser=NULL;
        window=NULL;
        field=NULL;
        deliver(-1,NULL,0);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

void bd_web_close(void) { if(window)SendMessageW(window,WM_CLOSE,0,0); }
// The UI can interrupt a background read with a higher-priority request.
// Do not let the old close notification cancel a new read for the same key.
int bd_web_cancel(void) {
    if(starting)return 0;
    bd_web_close();
    while(count) {
        Message m=queue[--count];
        if(m.data) { SecureZeroMemory(m.data,m.size); free(m.data); }
    }
    return 1;
}
// Reuse this account's controller between actions. In-flight reads are
// superseded by a fresh nonce. A submitted write must always finish first.
int bd_site_reuse(Key key,Key account) {
    if(!window||mode!=15||profile!=key||owner!=account||!key||key==GUEST||!account||
       (social.correlation[0]&&!social.reading))return 0;
    BOOL loaded=social.loaded;
    social_clear();
    social.loaded=loaded;
    while(count) {
        Message m=queue[--count];
        if(m.data) { SecureZeroMemory(m.data,m.size); free(m.data); }
    }
    return 1;
}
int bd_web_route(Key user,int next) {
    if(!window||!browser||!user||(next!=8 && (next<1||next>3)))return 0;
    owner=user;
    mode=8;
    ShowWindow(window,SW_HIDE);
    swprintf_s(target,ARRAYSIZE(target),L"https://soundcloud.com%ls",paths[next==8?5:next]);
    return SUCCEEDED(browser->lpVtbl->Navigate(browser,target));
}

int bd_web_open(Key key,Key user,int what,const WCHAR *query) {
    if(!key || starting)return 0;
    if(window)return 0;
    if(what < -1 || what>15 || what==9 || what==12)return 0;
    if(what==15 && (key==GUEST || !user || *query))return 0;
    DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",folder,ARRAYSIZE(folder));
    if(!n || n+64>=ARRAYSIZE(folder))return 0;
    if(key==GUEST)wcscpy_s(folder+n,64,what==10 ? L"\\BloodDrop\\Links" : L"\\BloodDrop\\Public");
    else swprintf_s(folder+n,64,L"\\BloodDrop\\Accounts\\%llu",key);
    if(what==4 && (!*query || wcslen(query)>1536 ||
       wcsspn(query,L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.~%")!=wcslen(query)))return 0;
    if(what==15) {
        wcscpy_s(target,ARRAYSIZE(target),L"https://soundcloud.com/discover");
    } else if(what>=10) {
        if(wcsncmp(query,L"https://soundcloud.com/",23) || wcslen(query)>=ARRAYSIZE(target) ||
           wcsspn(query+23,L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_/:")!=wcslen(query+23))return 0;
        wcscpy_s(target,ARRAYSIZE(target),query);
    } else {
        swprintf_s(target,ARRAYSIZE(target),L"https://soundcloud.com%ls%ls",paths[what<0||what>=7?5:what],what==4?query:L"");
    }
    WNDCLASSW wc={0};
    wc.lpfnWndProc=account_proc;
    wc.hInstance=GetModuleHandleW(NULL);
    wc.lpszClassName=L"BloodDropAccount";
    wc.hCursor=LoadCursorW(NULL,IDC_ARROW);
    wc.hbrBackground=(HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassW(&wc);
    profile=key;
    mode=what;
    owner=user;
    generation++;
    RECT r;
    GetWindowRect(bd_window(),&r);
    int w=what<0?550:min(970,r.right-r.left),h=what<0?220:min(780,r.bottom-r.top);
    window=CreateWindowExW(0,wc.lpszClassName,what<0?L"Import SoundCloud token - BloodDrop":L"soundcloud.com - BloodDrop",
        WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,r.left+(r.right-r.left-w)/2,r.top+(r.bottom-r.top-h)/2,
        w,h,bd_window(),NULL,wc.hInstance,NULL);
    if(!window)return 0;
    BOOL dark=TRUE;
    DwmSetWindowAttribute(window,20,&dark,sizeof(dark));
    if(what<=0 || what==5 || what==6 || what==10)ShowWindow(window,SW_SHOWNORMAL);
    if(what<0) {
        DWORD style=WS_CHILD|WS_VISIBLE;
        HWND label=CreateWindowW(L"STATIC",L" Paste your own SoundCloud web token. Only SoundCloud receives it.\n Do not enter a password or an entire cookie header.",
            style,16,15,500,45,window,(HMENU)21,NULL,NULL);
        field=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",style|ES_PASSWORD|ES_AUTOHSCROLL,16,72,500,28,window,(HMENU)20,NULL,NULL);
        SendMessageW(field,EM_SETLIMITTEXT,2048,0);
        HWND submit=CreateWindowW(L"BUTTON",L"Import token",style|BS_DEFPUSHBUTTON,367,118,149,33,window,(HMENU)IDOK,NULL,NULL);
        WPARAM font=(WPARAM)GetStockObject(DEFAULT_GUI_FONT);
        SendMessageW(label,WM_SETFONT,font,TRUE);
        SendMessageW(field,WM_SETFONT,font,TRUE);
        SendMessageW(submit,WM_SETFONT,font,TRUE);
        SetFocus(field);
    } else start();
    return 1;
}
