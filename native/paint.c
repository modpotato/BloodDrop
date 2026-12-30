// Win32 drawing bridge. All dimensions entering this file are device-independent.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <wchar.h>

HWND bd_window(void);
float bd_scale(void);

// GDI+ flat API. The Windows SDK's C++ wrappers are unavailable in C.
typedef void *Gp;
typedef struct { UINT version; void *debug; BOOL noThread, noCodecs; } Startup;
typedef struct { int x,y; } XY;
typedef struct { float x,y; } PointF;
extern int GdiplusStartup(ULONG_PTR*,Startup*,void*);
extern int GdipCreateFromHDC(HDC,Gp*);
extern int GdipDeleteGraphics(Gp);
extern int GdipSetSmoothingMode(Gp,int);
extern int GdipSetInterpolationMode(Gp,int);
extern int GdipSetPixelOffsetMode(Gp,int);
extern int GdipCreateSolidFill(UINT,Gp*);
extern int GdipDeleteBrush(Gp);
extern int GdipCreatePath(int,Gp*);
extern int GdipAddPathArcI(Gp,int,int,int,int,float,float);
extern int GdipClosePathFigure(Gp);
extern int GdipDeletePath(Gp);
extern int GdipFillPath(Gp,Gp,Gp);
extern int GdipDrawPath(Gp,Gp,Gp);
extern int GdipAddPathBeziers(Gp,const PointF*,int);
extern int GdipFillRectangleI(Gp,Gp,int,int,int,int);
extern int GdipFillPolygonI(Gp,Gp,XY*,int,int);
extern int GdipLoadImageFromFile(const wchar_t*,Gp*);
extern int GdipBitmapGetPixel(Gp,int,int,UINT*);
extern int GdipBitmapSetPixel(Gp,int,int,UINT);
extern int GdipGetImageWidth(Gp,UINT*);
extern int GdipGetImageHeight(Gp,UINT*);
extern int GdipCreateTexture(Gp,int,Gp*);
extern int GdipCreateBitmapFromHBITMAP(HBITMAP,HPALETTE,Gp*);
extern int GdipCreateBitmapFromScan0(int,int,int,int,BYTE*,Gp*);
extern int GdipGetImageGraphicsContext(Gp,Gp*);
extern int GdipCreateHICONFromBitmap(Gp,HICON*);
extern int GdipCreatePen1(UINT,float,int,Gp*);
extern int GdipDeletePen(Gp);
extern int GdipDrawEllipseI(Gp,Gp,int,int,int,int);
extern int GdipResetTextureTransform(Gp);
extern int GdipTranslateTextureTransform(Gp,float,float,int);
extern int GdipScaleTextureTransform(Gp,float,float,int);
extern int GdipSetClipRectI(Gp,int,int,int,int,int);
extern int GdipResetClip(Gp);
extern int GdipCreateLineBrushI(XY*,XY*,UINT,UINT,int,Gp*);
extern int GdipDisposeImage(Gp);
extern int GdipGetImageThumbnail(Gp,UINT,UINT,Gp*,void*,void*);
extern int GdipAddPathBezierI(Gp,int,int,int,int,int,int,int,int);

static HDC back;
static HBITMAP bitmap;
static Gp g;
static int width,height;
static float scale;
static BYTE *surface;
static struct {
    BYTE *pixels, *source;
    size_t bytes;
    int top,glass;
    BOOL valid;
} player;
static HFONT fonts[4][160];
static void install_icon(void);

static int px(int v) { return (int)(v*scale+(v>=0?0.5f:-0.5f)); }
#include "design.inc"
static UINT argb(UINT rgb) { return tone(rgb)|0xff000000; }

void bd_refresh(HDC dc) {
    if(back) BitBlt(dc,0,0,width,height,back,0,0,SRCCOPY);
}

void bd_begin(void) {
    static ULONG_PTR token;
    if(!token) {
        Startup st={.version=1};
        GdiplusStartup(&token,&st,NULL);
        if(GetFileAttributesW(L"assets\\lucide.ttf")==INVALID_FILE_ATTRIBUTES) {
            wchar_t path[32768];
            if(GetModuleFileNameW(NULL,path,32768)) {
                wchar_t *last=wcsrchr(path,L'\\');
                if(last) { *last=0; SetCurrentDirectoryW(path); }
            }
        }
        AddFontResourceExW(L"assets\\lucide.ttf",FR_PRIVATE,0);
        install_icon();
    }
    RECT r; GetClientRect(bd_window(),&r);
    scale=bd_scale();
    if(back && r.right==width && r.bottom==height) return;
    if(back) { GdipDeleteGraphics(g); DeleteDC(back); DeleteObject(bitmap); }
    width=max(1,r.right); height=max(1,r.bottom);
    HDC dc=GetDC(bd_window());
    back=CreateCompatibleDC(dc);
    // Keep the software renderer in CPU memory. Drawing GDI+ into a device
    // bitmap forced repeated GPU readbacks between text, gradients and covers.
    BITMAPINFO fmt={0};
    fmt.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    fmt.bmiHeader.biWidth=width;
    fmt.bmiHeader.biHeight=-height;
    fmt.bmiHeader.biPlanes=1;
    fmt.bmiHeader.biBitCount=32;
    void *pixels=NULL;
    bitmap=CreateDIBSection(dc,&fmt,DIB_RGB_COLORS,&pixels,NULL,0);
    surface=pixels;
    player.valid=FALSE;
    if(!bitmap)bitmap=CreateCompatibleBitmap(dc,width,height);
    ReleaseDC(bd_window(),dc);
    SelectObject(back,bitmap);
    SetBkMode(back,TRANSPARENT);
    GdipCreateFromHDC(back,&g);
    GdipSetSmoothingMode(g,4);
    GdipSetInterpolationMode(g,3);
    GdipSetPixelOffsetMode(g,4);
}

void bd_end(void) {
    HDC dc=GetDC(bd_window());
    bd_refresh(dc);
    ReleaseDC(bd_window(),dc);
}

// Cache just the pixels behind the transport and the finished glass/shadow.
// Changes elsewhere on the page don't invalidate this strip.
int bd_player_begin(int y,int glass,int progress_only) {
    int top=max(0,px(y-32));
    if(!surface || top>=height)return 0;
    size_t bytes=(size_t)(height-top)*width*4;
    if(bytes!=player.bytes) {
        free(player.source);
        free(player.pixels);
        player.source=malloc(bytes);
        player.pixels=malloc(bytes);
        player.bytes=bytes;
        player.valid=FALSE;
    }
    if(!player.pixels||!player.source)return 0;
    GdiFlush();
    BYTE *region=surface+(size_t)top*width*4;
    if(player.valid && player.top==top && player.glass==glass &&
       (progress_only || !memcmp(region,player.source,bytes))) {
        memcpy(region,player.pixels,bytes);
        return 1;
    }
    if(progress_only)return 0;
    memcpy(player.source,region,bytes);
    player.top=top;
    player.glass=glass;
    player.valid=FALSE;
    return 0;
}

void bd_player_save(void) {
    if(!surface||!player.pixels||!player.source)return;
    GdiFlush();
    memcpy(player.pixels,surface+(size_t)player.top*width*4,player.bytes);
    player.valid=TRUE;
}

void bd_player_end(void) {
    HDC dc=GetDC(bd_window());
    BitBlt(dc,0,player.top,width,height-player.top,back,0,player.top,SRCCOPY);
    ReleaseDC(bd_window(),dc);
}

void bd_clip(int x,int y,int w,int h) {
    SelectClipRgn(back,NULL);
    GdipResetClip(g);
    if(w>0) {
        IntersectClipRect(back,px(x),px(y),px(x+w),px(y+h));
        GdipSetClipRectI(g,px(x),px(y),px(w),px(h),0);
    }
}

static void rounded(Gp graphics,int x,int y,int w,int h,int radius,Gp brush) {
    int d=min(radius*2,min(w,h));
    if(d<2) { GdipFillRectangleI(graphics,brush,x,y,w,h); return; }
    Gp path=NULL;
    GdipCreatePath(0,&path);
    GdipAddPathArcI(path,x,y,d,d,180,90);
    GdipAddPathArcI(path,x+w-d,y,d,d,270,90);
    GdipAddPathArcI(path,x+w-d,y+h-d,d,d,0,90);
    GdipAddPathArcI(path,x,y+h-d,d,d,90,90);
    GdipClosePathFigure(path);
    GdipFillPath(graphics,brush,path);
    GdipDeletePath(path);
}

static void box(int x,int y,int w,int h,int radius,Gp brush) {
    rounded(g,x,y,w,h,radius,brush);
}

void bd_rect(int x,int y,int w,int h,int r,UINT rgb) {
    if(w<=0||h<=0)return;
    Gp brush=NULL;
    GdipCreateSolidFill(argb(rgb),&brush);
    box(px(x),px(y),px(x+w)-px(x),px(y+h)-px(y),px(r),brush);
    GdipDeleteBrush(brush);
}

void bd_ring(int x, int y, int d, int thickness, UINT rgb) {
    Gp pen=NULL;
    GdipCreatePen1(argb(rgb),scale*thickness,2,&pen);
    GdipDrawEllipseI(g,pen,px(x-d/2),px(y-d/2),px(d),px(d));
    GdipDeletePen(pen);
}

// Frost only the artwork beneath the player. Downsample with a box filter
// and interpolate back through a rounded mask before drawing the controls.
void bd_glass(int left, int top, int width, int height, int radius) {
    int x=px(left),y=px(top),w=px(width),h=px(height),r=px(radius);
    int sw=max(2,w/px(tune[5])),sh=max(2,h/px(tune[5]));
    HDC tiny=CreateCompatibleDC(back);
    HBITMAP reduced=CreateCompatibleBitmap(back,sw,sh);
    HGDIOBJ old=SelectObject(tiny,reduced);
    SetStretchBltMode(tiny,HALFTONE);
    SetBrushOrgEx(tiny,0,0,NULL);
    StretchBlt(tiny,0,0,sw,sh,back,x,y,w,h,SRCCOPY);
    SelectObject(tiny,old);
    DeleteDC(tiny);
    Gp img=NULL,brush=NULL;
    if(!GdipCreateBitmapFromHBITMAP(reduced,NULL,&img)){
        if(!GdipCreateTexture(img,3,&brush)) {
            GdipTranslateTextureTransform(brush,(float)x,(float)y,0);
            GdipScaleTextureTransform(brush,(float)w/sw,(float)h/sh,0);
            box(x,y,w,h,r,brush);
            GdipDeleteBrush(brush);
        }
        GdipDisposeImage(img);
    }
    DeleteObject(reduced);
    GdipCreateSolidFill(0x9d000000|ink[12],&brush);
    box(x,y,w,h,r,brush);
    GdipDeleteBrush(brush);
    GdipCreateSolidFill(((UINT)(255*tune[4]/100)<<24)|ink[17],&brush);
    box(x+1,y+1,w-2,h-2,r-1,brush);
    GdipDeleteBrush(brush);
}

void bd_fade(int x,int y,int w,int h,int radius,UINT a,UINT b) {
    if(tone(a)!=a)a=argb(a);
    if(tone(b)!=b)b=argb(b);
    XY start={px(x)-1,0},end={px(x+w)+1,0};
    Gp brush=NULL;
    if(a==b)GdipCreateSolidFill(a,&brush);
    else GdipCreateLineBrushI(&start,&end,a,b,0,&brush);
    box(px(x),px(y),px(w),px(h),px(radius),brush);
    GdipDeleteBrush(brush);
}

// Negative height requests character (em) height rather than line height.
static void select_text(int size,int face,UINT rgb) {
    rgb=tone(rgb);
    int s=min(159,px(face==3?size:max(9,size+tune[0])));
    HFONT *f=&fonts[face][s];
    if(!*f) *f=CreateFontW(-s,0,0,0,face==2?700:face==1?600:400,0,0,0,
        DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,face==3?L"lucide":*family?family:face==1?L"Segoe UI Semibold":L"Segoe UI");
    SelectObject(back,*f);
    SetTextColor(back,RGB((rgb>>16)&255,(rgb>>8)&255,rgb&255));
}
static void label(int x,int y,int w,int h,int size,int face,UINT rgb,int align,const wchar_t* text) {
    if(w<1||!*text)return;
    select_text(size,face,rgb);
    RECT rr={px(x),px(y),px(x+w),px(y+h)};
    DrawTextW(back,text,-1,&rr,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS|align);
}
void bd_text(int x,int y,int w,int h,int size,int face,UINT rgb,int align,const wchar_t* text) {
    label(x,y,w,h,size,face,rgb,align,text);
}
int bd_measure(int size,int face,const WCHAR *value) {
    SIZE extent={0};
    if(!*value||scale<=0)return 0;
    select_text(size,face,0);
    GetTextExtentPoint32W(back,value,(int)wcslen(value),&extent);
    return (int)(extent.cx/scale+0.99f);
}
void bd_input(int x,int y,int w,int h,int size,int caret,int selected,UINT color,const WCHAR *value) {
    if(w<=0 || h<=0)return;
    select_text(size,0,color);
    int len=(int)wcslen(value), saved=SaveDC(back);
    caret=min(max(0,caret),len);
    SIZE pos={0},all={0};
    TEXTMETRICW info;
    GetTextMetricsW(back,&info);
    GetTextExtentPoint32W(back,value,caret,&pos);
    GetTextExtentPoint32W(back,value,len,&all);
    RECT area={px(x),px(y),px(x+w),px(y+h)};
    IntersectClipRect(back,area.left,area.top,area.right,area.bottom);
    int tx=area.left-max(0,pos.cx+px(4)-px(w)), ty=area.top+(px(h)-info.tmHeight)/2;
    if(selected) {
        RECT mark={tx,ty,tx+all.cx,ty+info.tmHeight};
        UINT rgb=ink[9];
        SetDCBrushColor(back,RGB(rgb>>16,rgb>>8,rgb));
        FillRect(back,&mark,(HBRUSH)GetStockObject(DC_BRUSH));
    }
    TextOutW(back,tx,ty,value,len);
    if(!selected) {
        RECT cursor={tx+pos.cx+1,ty+1,tx+pos.cx+1+max(1,px(1)),ty+info.tmHeight-1};
        SetDCBrushColor(back,GetTextColor(back));
        FillRect(back,&cursor,(HBRUSH)GetStockObject(DC_BRUSH));
    }
    RestoreDC(back,saved);
}
void bd_icon(int x,int y,int size,int code,UINT rgb) {
    wchar_t text[2]={(wchar_t)code,0};
    label(x-size,y-size,2*size,2*size,size,3,rgb,1,text);
}

// The two states share a silhouette, independent of the selected text font.
void bd_heart(int x,int y,int size,int filled,UINT rgb) {
    PointF p[] = {
        {0,-5}, {3.5f,-10}, {10,-8}, {10,-2.5f},
        {10,1.5f}, {6,5}, {0,9},
        {-6,5}, {-10,1.5f}, {-10,-2.5f},
        {-10,-8}, {-3.5f,-10}, {0,-5}
    };
    float unit=scale*size/24.0f;
    for(size_t i=0;i<ARRAYSIZE(p);i++) {
        p[i].x=x*scale+p[i].x*unit;
        p[i].y=y*scale+p[i].y*unit;
    }
    Gp path=NULL,pen=NULL,brush=NULL;
    if(GdipCreatePath(0,&path))return;
    GdipAddPathBeziers(path,p,ARRAYSIZE(p));
    GdipClosePathFigure(path);
    if(filled && !GdipCreateSolidFill(argb(rgb),&brush)) {
        GdipFillPath(g,brush,path);
        GdipDeleteBrush(brush);
    }
    if(!GdipCreatePen1(argb(rgb),unit*2,2,&pen)) {
        GdipDrawPath(g,pen,path);
        GdipDeletePen(pen);
    }
    GdipDeletePath(path);
}

void bd_triangle(int x,int y,int size,int dir,UINT rgb) {
    int r=size/2;
    XY p[3]={{px(x-dir*r),px(y-r)},{px(x+dir*r),px(y)},{px(x-dir*r),px(y+r)}};
    Gp brush=NULL;
    GdipCreateSolidFill(argb(rgb),&brush);
    GdipFillPolygonI(g,brush,p,3,0);
    GdipDeleteBrush(brush);
}

void bd_drop(int x,int y,UINT rgb) {
    Gp path=NULL,brush=NULL;
    GdipCreatePath(0,&path);
    GdipAddPathBezierI(path,px(x+16),px(y),px(x+13),px(y+7),px(x+2),px(y+14),px(x+2),px(y+22));
    GdipAddPathBezierI(path,px(x+2),px(y+22),px(x+2),px(y+40),px(x+30),px(y+40),px(x+30),px(y+22));
    GdipAddPathBezierI(path,px(x+30),px(y+22),px(x+30),px(y+14),px(x+19),px(y+7),px(x+16),px(y));
    GdipClosePathFigure(path);
    GdipCreateSolidFill(argb(rgb),&brush);
    GdipFillPath(g,brush,path);
    GdipDeletePath(path); GdipDeleteBrush(brush);
}

// Reuse the in-app mark for the taskbar and the Windows task switcher.
static void install_icon(void) {
    Gp img=NULL;
    HICON icon=NULL;
    if(GdipCreateBitmapFromScan0(80,80,0,0x26200a,NULL,&img))return;
    if(!GdipGetImageGraphicsContext(img,&g)){
        scale=2;
        GdipSetSmoothingMode(g,4);
        bd_drop(4,2,0xff4437);
        const int bars[5]={6,12,19,10,6};
        for(int i=0;i<5;i++)bd_rect(11+i*4,23-bars[i]/2,2,bars[i],1,0xffffff);
        GdipDeleteGraphics(g);
        g=NULL;
        if(!GdipCreateHICONFromBitmap(img,&icon)){
            SendMessageW(bd_window(),WM_SETICON,ICON_BIG,(LPARAM)icon);
            SendMessageW(bd_window(),WM_SETICON,ICON_SMALL,(LPARAM)icon);
        }
    }
    GdipDisposeImage(img);
}

typedef struct { Gp brush,wash; UINT w,h,serial,tint,colors[8][8]; wchar_t name[256]; } Image;
static Image cache[96];
static unsigned next;
BOOL bd_art(const wchar_t *url, wchar_t *local);
static Image *load(const wchar_t* name) {
    wchar_t file[256];
    if(!wcsncmp(name,L"https://al.sndcdn.com/labs-",27) && wcschr(name,L'?')) {
        if(!bd_art(name,file))return NULL;
        name=file;
    }
    if(!*name || wcslen(name)>=256)return NULL;
    for(int i=0;i<96;i++)if(wcscmp(name,cache[i].name)==0)return &cache[i];
    if(!wcsncmp(name,L".local/art/mix-",15) && GetFileAttributesW(name)==INVALID_FILE_ATTRIBUTES)return NULL;
    const wchar_t *key=name;
    if(!wcsncmp(name,L"https://",8)) {
        if(!bd_art(name,file))return NULL;
        name=file;
    }
    Image *it=&cache[next++%96];
    if(it->brush)GdipDeleteBrush(it->brush);
    if(it->wash)GdipDeleteBrush(it->wash);
    *it=(Image){0};
    it->serial=(UINT)next;
    wcscpy_s(it->name,256,key);
    Gp raw=NULL, thumb=NULL;
    if(!GdipLoadImageFromFile(name,&raw)) {
        GdipGetImageWidth(raw,&it->w);
        GdipGetImageHeight(raw,&it->h);
        if(it->w>512 && it->w==it->h && !wcsncmp(name,L".local/",7)
           && !GdipGetImageThumbnail(raw,512,512,&thumb,NULL,NULL)) {
            GdipDisposeImage(raw);
            raw=thumb;
            it->w=it->h=512;
        }
        // Average a small grid once, while this bitmap is already decoded.
        unsigned red=0,green=0,blue=0,n=0;
        for(unsigned y=1;y<16;y+=2)for(unsigned x=1;x<16;x+=2) {
            UINT pixel=0;
            if(!GdipBitmapGetPixel(raw,x*it->w/16,y*it->h/16,&pixel) && pixel>>24) {
                red+=(pixel>>16)&255; green+=(pixel>>8)&255; blue+=pixel&255; n++;
                it->colors[y/2][x/2]=pixel&0xffffff;
            }
        }
        if(n)it->tint=0xff000000|(red/n<<16)|(green/n<<8)|(blue/n);
        GdipCreateTexture(raw,0,&it->brush);
        GdipDisposeImage(raw);
    }
    return it;
}
// Reuse the scaled, antialiased thumbnail at its final pixel size. In
// particular, scrolling doesn't change the crop or rounded corner mask.
typedef struct {
    UINT serial;
    int x,y,w,h,dw,dh,r;
} Crop;
typedef struct { Crop crop; HDC dc; HBITMAP dib; } Thumbnail;
static Thumbnail thumbnails[96];
static unsigned oldest;

static int picture(Image *im,int x,int y,Crop crop,float factor) {
    int w=crop.dw,h=crop.dh;
    Thumbnail *thumb=NULL;
    if(w<=512 && h<=512) {
        for(unsigned i=0;i<ARRAYSIZE(thumbnails);i++) {
            if(!memcmp(&thumbnails[i].crop,&crop,sizeof(crop))) { thumb=&thumbnails[i]; break; }
        }
        if(!thumb) {
            Thumbnail *slot=&thumbnails[oldest++%ARRAYSIZE(thumbnails)];
            if(slot->dc)DeleteDC(slot->dc);
            if(slot->dib)DeleteObject(slot->dib);
            *slot=(Thumbnail){0};
            BITMAPINFO bi={0};
            bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth=w;
            bi.bmiHeader.biHeight=-h;
            bi.bmiHeader.biPlanes=1;
            bi.bmiHeader.biBitCount=32;
            BYTE *bits=NULL;
            slot->dib=CreateDIBSection(back,&bi,DIB_RGB_COLORS,(void**)&bits,NULL,0);
            Gp buffer=NULL, graphics=NULL;
            if(bits && !GdipCreateBitmapFromScan0(w,h,w*4,0xe200b,bits,&buffer) &&
               !GdipGetImageGraphicsContext(buffer,&graphics)) {
                GdipSetSmoothingMode(graphics,4);
                GdipSetInterpolationMode(graphics,6);
                GdipSetPixelOffsetMode(graphics,4);
                Gp brush=im->brush;
                GdipResetTextureTransform(brush);
                GdipTranslateTextureTransform(brush,w*0.5f-(crop.x+crop.w*0.5f)*factor,
                    h*0.5f-(crop.y+crop.h*0.5f)*factor,0);
                GdipScaleTextureTransform(brush,factor,factor,0);
                rounded(graphics,0,0,w,h,crop.r,brush);
                GdipDeleteGraphics(graphics);
                slot->dc=CreateCompatibleDC(back);
                if(slot->dc && SelectObject(slot->dc,slot->dib)) {slot->crop=crop;thumb=slot;}
            }
            if(buffer)GdipDisposeImage(buffer);
        }
    }
    if(thumb && AlphaBlend(back,x,y,w,h,thumb->dc,0,0,w,h,
                           (BLENDFUNCTION){AC_SRC_OVER,0,255,AC_SRC_ALPHA}))return 1;
    Gp brush=im->brush;
    GdipResetTextureTransform(brush);
    GdipTranslateTextureTransform(brush,x+w*0.5f-(crop.x+crop.w*0.5f)*factor,
        y+h*0.5f-(crop.y+crop.h*0.5f)*factor,0);
    GdipScaleTextureTransform(brush,factor,factor,0);
    box(x,y,w,h,crop.r,brush);
    return 1;
}

// A negative tile selects the entire image. Nonnegative tiles address a 3x3 atlas.
int bd_image(int x,int y,int w,int h,int r,int tile,const wchar_t* name) {
    if(w==h && (r<w/2||!tune[14]))r=min(tune[1],w/2);
    Image *im=load(name);
    if(!im||!im->brush||im->w<3||im->h<3||w<=0||h<=0)return 0;
    int sw=im->w,sh=im->h,sx=0,sy=0;
    if(tile>=0){sw/=3;sh/=3;sx=tile%3*sw;sy=tile/3*sh;}
    if(sw<3 || sh<3)return 0;
    int dw=px(w),dh=px(h);
    float factor=max((float)dw/(sw-2),(float)dh/(sh-2));
    return picture(im,px(x),px(y),(Crop){im->serial,sx,sy,sw,sh,dw,dh,px(r)},factor);
}

// Draw an individual square from a user-supplied cover sheet.
int bd_region(int x,int y,int size,int radius,int sx,int sy,int edge,const wchar_t *name) {
    radius=tune[1];
    Image *im=load(name);
    if(!im||!im->brush||sx<0||sy<0||edge<=0||sx+edge>(int)im->w||sy+edge>(int)im->h)return 0;
    float factor=(float)px(size)/edge;
    return picture(im,px(x),px(y),(Crop){im->serial,sx,sy,edge,edge,px(size),px(size),px(radius)},factor);
}

UINT bd_tint(const WCHAR *name) {
    Image *im=load(name);
    UINT sample=im && im->tint?im->tint:ink[9];
    return 0xff000000|blend(0x201b26,sample,126);
}

// Low-frequency color field from the actual jacket. Cache the small texture,
// then use GDI+ interpolation for every size, DPI and scroll position.
int bd_wash(int x,int y,int w,int h,int r,const WCHAR *name) {
    Image *im=load(name);
    if(!im || !im->tint || w<=0 || h<=0)return 0;
    if(!im->wash) {
        Gp map=NULL;
        if(GdipCreateBitmapFromScan0(8,8,0,0x26200a,NULL,&map))return 0;
        for(int i=0;i<8;i++)for(int j=0;j<8;j++) {
            unsigned rr=0,gg=0,bb=0,total=0;
            for(int u=max(0,i-2);u<=min(7,i+2);u++)for(int v=max(0,j-2);v<=min(7,j+2);v++) {
                UINT p=im->colors[u][v];
                int weight=(3-abs(u-i))*(3-abs(v-j));
                rr+=weight*(p>>16);gg+=weight*((p>>8)&255);bb+=weight*(p&255);total+=weight;
            }
            UINT rgb=(rr/total<<16)|(gg/total<<8)|(bb/total);
            GdipBitmapSetPixel(map,j,i,0xff000000|rgb);
        }
        GdipCreateTexture(map,3,&im->wash);
        GdipDisposeImage(map);
    }
    if(!im->wash)return 0;
    GdipResetTextureTransform(im->wash);
    GdipTranslateTextureTransform(im->wash,(float)px(x-w/8),(float)px(y-h/8),0);
    GdipScaleTextureTransform(im->wash,(float)px(w)*1.25f/8,(float)px(h)*1.25f/8,0);
    box(px(x),px(y),px(w),px(h),px(r),im->wash);
    return 1;
}

void bd_wave(int x,int y,int w,int h,int split,int hover,const BYTE *levels,size_t len) {
    if(!len || w<=0 || h<=0)return;
    Gp paints[6]={0};
    UINT colors[3]={h<45?argb(6|0x7e000000):0xe8ffffff,0xff000000|ink[7],0xffffffff};
    for(int i=0;i<3;i++) {
        GdipCreateSolidFill(colors[i],&paints[i]);
        GdipCreateSolidFill((colors[i]&0xffffff)|0x56000000,&paints[3+i]);
    }
    GdipSetSmoothingMode(g,3);
    int stride=h<45 || w>950?3:2;
    for(int p=0;p<w;p+=stride) {
        size_t first=len*p/w, end=len*min(p+stride,w)/w;
        int peak=levels[first];
        for(size_t j=first+1;j<end;j++)peak=max(peak,levels[j]);
        int bar=2+(h-2)*peak/255, col=p<split?1:p<hover?2:0;
        int left=px(x+p), bw=max(1,px(x+p+stride)-left-1);
        GdipFillRectangleI(g,paints[col],left,px(y-bar),bw,px(y)-px(y-bar));
        GdipFillRectangleI(g,paints[col+3],left,px(y)+1,bw,max(1,px(bar/2)));
    }
    GdipSetSmoothingMode(g,4);
    for(int i=0;i<6;i++)GdipDeleteBrush(paints[i]);
}

// Return the full text height even when the preview is collapsed.
int bd_paragraph(int x,int y,int w,int cap,UINT rgb,const WCHAR *value) {
    if(!*value || w<=0 || scale<=0)return 0;
    select_text(14,0,rgb);
    RECT area={px(x),px(y),px(x+w),px(y)};
    UINT opts=DT_NOPREFIX|DT_WORDBREAK|DT_EDITCONTROL|DT_EXPANDTABS;
    DrawTextW(back,value,-1,&area,opts|DT_CALCRECT);
    int full=(int)((area.bottom-area.top)/scale+0.99f);
    area.right=px(x+w);
    area.bottom=px(y+min(full,cap)+1);
    if(area.top<height && area.bottom>0)DrawTextW(back,value,-1,&area,opts|DT_WORD_ELLIPSIS);
    return full;
}

void bd_banner_end(int x,int y,int w,int h) {
    HDC dc=GetDC(bd_window());
    BitBlt(dc,px(x),px(y),px(w),px(h),back,px(x),px(y),SRCCOPY);
    ReleaseDC(bd_window(),dc);
}
