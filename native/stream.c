// The Windows media stack owns HLS, decoding and audio output. All WinRT
// operations run on a dedicated MTA thread. The Blood UI only posts intent
// and reads the latest position. No browser or child window is involved.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <roapi.h>
#include <windows.media.playback.h>
#include <windows.media.core.h>
#include <process.h>
#include <wchar.h>

typedef __x_ABI_CWindows_CMedia_CPlayback_CIMediaPlayer Player;
typedef __x_ABI_CWindows_CMedia_CPlayback_CIMediaPlayer3 Player3;
typedef __x_ABI_CWindows_CMedia_CPlayback_CIMediaPlaybackSession Session;
typedef __x_ABI_CWindows_CMedia_CPlayback_CIMediaPlayerSource2 PlayerSource;
typedef __x_ABI_CWindows_CMedia_CPlayback_CIMediaPlaybackSource PlaybackSource;
typedef __x_ABI_CWindows_CMedia_CCore_CIMediaSourceStatics SourceFactory;
typedef __x_ABI_CWindows_CMedia_CCore_CIMediaSource2 Source;
typedef __x_ABI_CWindows_CFoundation_CIUriRuntimeClassFactory UriFactory;
typedef __x_ABI_CWindows_CFoundation_CIUriRuntimeClass Uri;
typedef __x_ABI_CWindows_CFoundation_CTimeSpan Span;
typedef __x_ABI_CWindows_CFoundation_CIClosable Closable;
typedef __x_ABI_CWindows_CMedia_CPlayback_CMediaPlaybackState PlaybackState;
typedef __FITypedEventHandler_2_Windows__CMedia__CPlayback__CMediaPlayer_IInspectable Ended;
typedef __FITypedEventHandler_2_Windows__CMedia__CPlayback__CMediaPlayer_Windows__CMedia__CPlayback__CMediaPlayerFailedEventArgs Failed;
typedef __x_ABI_CWindows_CMedia_CPlayback_CIMediaPlayerFailedEventArgs Failure;

// SDK WinRT interfaces are declared, but their GUIDs aren't in uuid.lib.
static const IID iidPlayer={0x381a83cb,0x6fff,0x499b,{0x8d,0x64,0x28,0x85,0xdf,0xc1,0x24,0x9e}};
static const IID iidPlayer3={0xee0660da,0x031b,0x4feb,{0xbd,0x9b,0x92,0xe0,0xa0,0xa8,0xd2,0x99}};
static const IID iidSource2={0x82449b9f,0x7322,0x4c0b,{0xb0,0x3b,0x3e,0x69,0xa4,0x82,0x60,0xc5}};
static const IID iidPlayback={0xef9dc2bc,0x9317,0x4696,{0xb0,0x51,0x2b,0xad,0x64,0x31,0x77,0xb5}};
static const IID iidUri={0x44a9796f,0x723e,0x4fdf,{0xa2,0x18,0x03,0x3e,0x75,0xb0,0xc0,0x84}};
static const IID iidSource={0xf77d6fa4,0x4652,0x410e,{0xb1,0xd8,0xe9,0xa5,0xe2,0x45,0xa4,0x5c}};
static const IID iidClose={0x30d5a829,0x7fa4,0x4026,{0x83,0xbb,0xd7,0x5b,0xae,0x4e,0xa9,0x9e}};
static const IID iidEnded={0xf1a6a51e,0xd078,0x5c40,{0xba,0x3f,0x34,0x88,0x70,0xba,0x5c,0x87}};
static const IID iidFailed={0x362c45a7,0x3a0a,0x5e27,{0x99,0xce,0xcf,0xf6,0xd1,0xb7,0x70,0xe1}};

enum { UNAVAILABLE=-2, FAILED_STREAM=-1, STOPPED, OPENING, PLAYING, PAUSED, FINISHED };
static SRWLOCK lock=SRWLOCK_INIT;
static HANDLE changed,thread;
static struct {
    unsigned generation, seek;
    BOOL quit, play;
    int volume, target, position, length, state;
    WCHAR url[12288];
    Player *active;
} control;

#define OBSERVER(TYPE,ARGS,NAME,IID_NAME,STATUS) \
    static ULONG STDMETHODCALLTYPE NAME##_add(TYPE *self) { (void)self; return 2; } \
    static ULONG STDMETHODCALLTYPE NAME##_release(TYPE *self) { (void)self; return 1; } \
    static HRESULT STDMETHODCALLTYPE NAME##_query(TYPE *self,REFIID iid,void **out) { \
        *out=NULL; \
        if(!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_IAgileObject) && !IsEqualIID(iid,&IID_NAME))return E_NOINTERFACE; \
        *out=self; return S_OK; \
    } \
    static HRESULT STDMETHODCALLTYPE NAME##_invoke(TYPE *self,Player *p,ARGS *args) { \
        (void)self; (void)args; \
        AcquireSRWLockExclusive(&lock); \
        if(control.active==p)control.state=STATUS; \
        ReleaseSRWLockExclusive(&lock); \
        return S_OK; \
    } \
    static TYPE NAME={&(TYPE##Vtbl){NAME##_query,NAME##_add,NAME##_release,NAME##_invoke}}

typedef __FITypedEventHandler_2_Windows__CMedia__CPlayback__CMediaPlayer_IInspectableVtbl EndedVtbl;
typedef __FITypedEventHandler_2_Windows__CMedia__CPlayback__CMediaPlayer_Windows__CMedia__CPlayback__CMediaPlayerFailedEventArgsVtbl FailedVtbl;
OBSERVER(Ended,IInspectable,ended,iidEnded,FINISHED);
OBSERVER(Failed,Failure,failed,iidFailed,FAILED_STREAM);

static HRESULT factory(PCWSTR name,REFIID iid,void **out) {
    HSTRING label=NULL;
    HRESULT hr=WindowsCreateString(name,(UINT32)wcslen(name),&label);
    if(SUCCEEDED(hr))hr=RoGetActivationFactory(label,iid,out);
    WindowsDeleteString(label);
    return hr;
}

typedef struct { Player *player; Session *session; EventRegistrationToken end,fail; } Engine;
#define RELEASE(x) do { if(x)(x)->lpVtbl->Release(x); } while(0)
#define CHECK(call) do { hr=(call); if(FAILED(hr))goto done; } while(0)

static HRESULT open_source(Engine *e,PCWSTR url,unsigned generation) {
    IActivationFactory *activation=NULL;
    IInspectable *instance=NULL;
    Player3 *v3=NULL;
    PlayerSource *input=NULL;
    PlaybackSource *playback=NULL;
    SourceFactory *sources=NULL;
    Source *source=NULL;
    UriFactory *uris=NULL;
    Uri *uri=NULL;
    HSTRING text=NULL;
    HRESULT hr;
    CHECK(factory(L"Windows.Media.Playback.MediaPlayer",&IID_IActivationFactory,(void**)&activation));
    CHECK(activation->lpVtbl->ActivateInstance(activation,&instance));
    CHECK(instance->lpVtbl->QueryInterface(instance,&iidPlayer,(void**)&e->player));
    CHECK(instance->lpVtbl->QueryInterface(instance,&iidPlayer3,(void**)&v3));
    CHECK(v3->lpVtbl->get_PlaybackSession(v3,&e->session));
    CHECK(instance->lpVtbl->QueryInterface(instance,&iidSource2,(void**)&input));
    CHECK(factory(L"Windows.Foundation.Uri",&iidUri,(void**)&uris));
    CHECK(WindowsCreateString(url,(UINT32)wcslen(url),&text));
    CHECK(uris->lpVtbl->CreateUri(uris,text,&uri));
    CHECK(factory(L"Windows.Media.Core.MediaSource",&iidSource,(void**)&sources));
    CHECK(sources->lpVtbl->CreateFromUri(sources,uri,&source));
    CHECK(source->lpVtbl->QueryInterface(source,&iidPlayback,(void**)&playback));
    CHECK(e->player->lpVtbl->put_AutoPlay(e->player,FALSE));
    CHECK(e->player->lpVtbl->add_MediaEnded(e->player,&ended,&e->end));
    CHECK(e->player->lpVtbl->add_MediaFailed(e->player,&failed,&e->fail));
    AcquireSRWLockExclusive(&lock);
    BOOL stale=control.generation!=generation || control.quit;
    if(!stale)control.active=e->player;
    ReleaseSRWLockExclusive(&lock);
    if(stale){hr=E_ABORT;goto done;}
    CHECK(input->lpVtbl->put_Source(input,playback));
done:
    WindowsDeleteString(text);
    RELEASE(uri); RELEASE(uris); RELEASE(playback); RELEASE(source); RELEASE(sources);
    RELEASE(input); RELEASE(v3); RELEASE(instance); RELEASE(activation);
    return hr;
}

static void close_source(Engine *e) {
    Player *p=e->player;
    if(p) {
        p->lpVtbl->remove_MediaEnded(p,e->end);
        p->lpVtbl->remove_MediaFailed(p,e->fail);
        p->lpVtbl->Pause(p);
        Closable *closable=NULL;
        if(SUCCEEDED(p->lpVtbl->QueryInterface(p,&iidClose,(void**)&closable))) {
            closable->lpVtbl->Close(closable);
            RELEASE(closable);
        }
    }
    RELEASE(e->session);
    RELEASE(p);
    *e=(Engine){0};
}

static unsigned __stdcall playback_thread(void *unused) {
    (void)unused;
    HRESULT init=RoInitialize(RO_INIT_MULTITHREADED);
    unsigned current=0,last_seek=0;
    Engine e={0};
    int level=-1,was_playing=-1;
    ULONGLONG opening=0;
    for(;;) {
        WaitForSingleObject(changed,e.player?40:INFINITE);
        WCHAR url[ARRAYSIZE(control.url)];
        AcquireSRWLockShared(&lock);
        unsigned generation=control.generation, seek=control.seek;
        int volume=control.volume, target=control.target, state=control.state;
        BOOL quit=control.quit, play=control.play;
        if(generation!=current)wcscpy_s(url,ARRAYSIZE(url),control.url);
        ReleaseSRWLockShared(&lock);
        if(quit)break;
        if(generation!=current) {
            close_source(&e);
            current=generation;
            if(!*url)continue;
            HRESULT hr=FAILED(init)?init:open_source(&e,url,current);
            SecureZeroMemory(url,sizeof(url));
            AcquireSRWLockExclusive(&lock);
            BOOL stale=control.generation!=current || control.quit;
            if(!stale && FAILED(hr)) {
                control.state=UNAVAILABLE;
                control.active=NULL;
            }
            state=control.state;
            play=control.play;
            volume=control.volume;
            target=control.target;
            seek=control.seek;
            if(!stale)SecureZeroMemory(control.url,sizeof(control.url));
            ReleaseSRWLockExclusive(&lock);
            if(stale||FAILED(hr)){close_source(&e);continue;}
            was_playing=level=-1;
            last_seek=seek-1;
            opening=GetTickCount64();
        }
        if(!e.player || state<=0 || state==FINISHED)continue;
        HRESULT hr=S_OK;
        if(level!=volume) {
            hr=e.player->lpVtbl->put_Volume(e.player,volume/100.0);
            level=volume;
        }
        PlaybackState actual=MediaPlaybackState_None;
        Span elapsed={0},length={0};
        if(SUCCEEDED(hr))hr=e.session->lpVtbl->get_PlaybackState(e.session,&actual);
        BOOL ready=actual==MediaPlaybackState_Playing || actual==MediaPlaybackState_Paused;
        if(ready && last_seek!=seek) {
            if(target || was_playing>=0) {
                Span when={(LONGLONG)target*10000};
                hr=e.session->lpVtbl->put_Position(e.session,when);
            }
            last_seek=seek;
        }
        if(SUCCEEDED(hr) && was_playing!=play && (ready||!target)) {
            hr=play?e.player->lpVtbl->Play(e.player):e.player->lpVtbl->Pause(e.player);
            was_playing=play;
        }
        if(ready && play==(actual==MediaPlaybackState_Playing))opening=GetTickCount64();
        if(GetTickCount64()-opening>25000)hr=E_FAIL;
        e.session->lpVtbl->get_Position(e.session,&elapsed);
        e.session->lpVtbl->get_NaturalDuration(e.session,&length);
        AcquireSRWLockExclusive(&lock);
        if(control.generation==current && control.state>0 && control.state!=FINISHED && play==control.play) {
            control.state=FAILED(hr)?FAILED_STREAM:!ready||play!=(actual==MediaPlaybackState_Playing)?OPENING:play?PLAYING:PAUSED;
            if(last_seek==control.seek && ready)control.position=(int)(elapsed.Duration/10000);
            if(length.Duration>0)control.length=(int)(length.Duration/10000);
        }
        ReleaseSRWLockExclusive(&lock);
    }
    close_source(&e);
    if(SUCCEEDED(init))RoUninitialize();
    return 0;
}

void bd_stream_open(const WCHAR *url,int volume,int start,int play) {
    if(!changed)changed=CreateEventW(NULL,FALSE,FALSE,NULL);
    if(changed && !thread)thread=(HANDLE)_beginthreadex(NULL,0,playback_thread,NULL,0,NULL);
    AcquireSRWLockExclusive(&lock);
    control.generation++;
    control.active=NULL;
    control.play=!!play;
    control.volume=volume;
    control.position=control.target=start;
    control.length=0;
    control.seek++;
    control.url[0]=0;
    if(thread && wcslen(url)<ARRAYSIZE(control.url)) {
        wcscpy_s(control.url,ARRAYSIZE(control.url),url);
        control.state=OPENING;
    } else control.state=UNAVAILABLE;
    ReleaseSRWLockExclusive(&lock);
    if(changed)SetEvent(changed);
}

void bd_stream_command(int command,int value) {
    AcquireSRWLockExclusive(&lock);
    if(!command) {
        control.generation++;
        control.active=NULL;
        control.state=STOPPED;
        SecureZeroMemory(control.url,sizeof(control.url));
    } else if(command==1) {
        control.play=!!value;
        if(control.state==PLAYING||control.state==PAUSED)control.state=OPENING;
    }
    else if(command==2)control.volume=value;
    else if(command==3){control.position=control.target=value;control.seek++;}
    ReleaseSRWLockExclusive(&lock);
    if(changed)SetEvent(changed);
}

int bd_stream_status(int *pos,int *length) {
    AcquireSRWLockShared(&lock);
    int state=control.state;
    *pos=max(0,control.position);
    *length=max(0,control.length);
    ReleaseSRWLockShared(&lock);
    return state;
}

void bd_stream_shutdown(void) {
    if(!changed)return;
    AcquireSRWLockExclusive(&lock);
    control.quit=TRUE;
    control.active=NULL;
    ReleaseSRWLockExclusive(&lock);
    SetEvent(changed);
    if(thread) {
        if(WaitForSingleObject(thread,2000)!=WAIT_OBJECT_0)return;
        CloseHandle(thread);
    }
    CloseHandle(changed);
}
