// Theme roles and device-independent layout settings are defined in Blood.
// RGB values are literal, 0x7e0000xx indexes a role in the active palette.
#include <commdlg.h>
#include <math.h>
#include <string.h>
static UINT ink[32];
static int tune[18];
static wchar_t family[LF_FACESIZE];
static HBITMAP wallpaper;
static int cached_side, cached_rail, cached_w, cached_h;
static float cached_scale;
static UINT tone(UINT color) {
    return (color&0xffffffe0u)==0x7e000000u ? ink[color & 31] : color;
}
void bd_design(const UINT *palette,size_t np,const int *options,size_t no,const wchar_t *name) {
    if(np!=ARRAYSIZE(ink)||no!=ARRAYSIZE(tune))return;
    if(memcmp(ink,palette,sizeof(ink))||memcmp(tune,options,sizeof(tune))){
        player.valid=FALSE;
        memcpy(ink,palette,sizeof(ink));
        memcpy(tune,options,sizeof(tune));
        if(wallpaper) { DeleteObject(wallpaper); wallpaper=NULL; }
    }
    if(wcscmp(name,family) && wcslen(name)<LF_FACESIZE){
        wcscpy_s(family,ARRAYSIZE(family),name);
        SelectObject(back,GetStockObject(DEFAULT_GUI_FONT));
        for(int f=0;f<3;f++)for(int i=0;i<160;i++)if(fonts[f][i]){
            DeleteObject(fonts[f][i]); fonts[f][i]=NULL;
        }
    }
}
static UINT blend(UINT a,UINT b,int v) {
    v=min(256,max(0,v));
    UINT x=256-v;
    return ((((a&0xff00ff)*x+(b&0xff00ff)*v)>>8)&0xff00ff) |
           ((((a&0x00ff00)*x+(b&0x00ff00)*v)>>8)&0x00ff00);
}
static int channel(int value){return min(255,max(0,value));}
static UINT grain(UINT rgb,int d) {
    return (channel((rgb>>16)+d)<<16)|(channel(((rgb>>8)&255)+d)<<8)|channel((rgb&255)+d);
}

// Draw a curved meniscus and tapered pendant beads. Layers follow the same
// contour at different widths to place highlights along the wet left edge.
static void liquid(Gp graphics,int left,int right,int y,int depth,int seed) {
    if(right-left<60 || depth<=0)return;
    for(int pass=0;pass<3;pass++) {
        XY a={left,y},b={left,y+max(4,depth)};
        Gp brush=NULL,path=NULL;
        UINT color=pass==0?ink[25]:pass==1?blend(ink[25],0,126):ink[26];
        GdipCreateLineBrushI(&a,&b,0xff000000|color,0xff000000|blend(color,ink[26],pass==0?80:25),0,&brush);
        GdipCreatePath(0,&path);
        int pos=left,base=y;
        unsigned random=seed;
        while(pos<right){
            random=1664525*random+1013904223;
            int width=min(right-pos,px(21+(random%64)));
            int x=pos+width/2;
            int len=depth*(int)(4+((random>>8)%9))/100;
            if((random>>23)%4==0)len=depth*(int)(25+(random>>16)%70)/100;
            if(width<px(14))len=0;
            int r=min(width/6,max(px(2),len/11));
            int top=y+min(px(6),depth/9);
            int tip=top+len;
            if(pass==2){
                if(len>px(14)){
                    int mark=max(1,r/4);
                    GdipFillRectangleI(graphics,brush,x-r/2-1,tip-r*2,mark,max(2,r));
                }
                pos+=width;
                continue;
            }
            if(pass==1){r=max(1,r-1);tip-=2;top-=1;}
            int neck=max(1,r/2);
            GdipAddPathBezierI(path,pos,base,x-neck,top,x-neck,top,x-neck,tip-r*2);
            GdipAddPathBezierI(path,x-neck,tip-r*2,x-neck,tip-r,x-r,tip-r,x-r,tip);
            GdipAddPathBezierI(path,x-r,tip,x-r,tip+r*2,x+r,tip+r*2,x+r,tip);
            GdipAddPathBezierI(path,x+r,tip,x+r,tip-r,x+neck,tip-r,x+neck,tip-r*2);
            int end=pos+width==right?y:top;
            GdipAddPathBezierI(path,x+neck,tip-r*2,x+neck,top,x+neck,top,pos+width,end);
            base=end;
            pos+=width;
        }
        if(pass!=2){
            GdipAddPathBezierI(path,right,base,right,y,left,y,left,y);
            GdipClosePathFigure(path);
            GdipFillPath(graphics,brush,path);
        }
        GdipDeletePath(path);
        GdipDeleteBrush(brush);
    }
}

void bd_backdrop(int side,int rail) {
    side=px(side);rail=px(rail);
    BOOL redraw=!wallpaper||cached_w!=width||cached_h!=height||cached_side!=side||cached_rail!=rail||cached_scale!=scale;
    HDC desk=CreateCompatibleDC(back);
    UINT *pixels=NULL;
    if(redraw){
        if(wallpaper)DeleteObject(wallpaper);
        BITMAPINFO bi={0};
        bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth=width;
        bi.bmiHeader.biHeight=-height;
        bi.bmiHeader.biPlanes=1;
        bi.bmiHeader.biBitCount=32;
        wallpaper=CreateDIBSection(back,&bi,DIB_RGB_COLORS,(void**)&pixels,NULL,0);
        cached_w=width;cached_h=height;cached_side=side;cached_rail=rail;cached_scale=scale;
    }
    if(!wallpaper){DeleteDC(desk);return;}
    HGDIOBJ prior=SelectObject(desk,wallpaper);
    if(redraw && pixels){
        unsigned seed=17;
        for(int y=0;y<height;y++) {
            float v=(float)y/height,fade=1.0f-v;
            for(int x=0;x<width;x++){
                float u=(float)x/width;
                float glow=fade*fade*(1-u)*(1-u)+0.72f*u*u*v*v;
                UINT rgb=x<side?ink[28]:x>=width-rail?ink[29]:ink[0];
                rgb=blend(rgb,ink[24],(int)(glow*tune[11]*1.85f));
                seed=seed*1664525+1013904223;
                pixels[y*width+x]=grain(rgb,((int)(seed>>24)-128)*tune[13]/160);
            }
        }
        if(tune[12]>0){
            Gp graphics=NULL;
            GdipCreateFromHDC(desk,&graphics);
            GdipSetSmoothingMode(graphics,4);
            liquid(graphics,side+px(164),width-max(rail,px(136))-px(16),0,px(tune[12]*42/100),1017);
            if(height>px(660))liquid(graphics,px(11),side-px(11),px(337),px(tune[12]*11/10),635);
            GdipDeleteGraphics(graphics);
        }
    }
    BitBlt(back,0,0,width,height,desk,0,0,SRCCOPY);
    SelectObject(desk,prior);
    DeleteDC(desk);
}

UINT bd_color_pick(UINT color) {
    static COLORREF swatches[16];
    for(int i=0;i<16;i++)swatches[i]=RGB(ink[i]>>16,ink[i]>>8,ink[i]);
    CHOOSECOLORW chooser={0};
    chooser.lStructSize=sizeof(chooser);
    chooser.hwndOwner=bd_window();
    chooser.rgbResult=RGB(color>>16,color>>8,color);
    chooser.lpCustColors=swatches;
    chooser.Flags=CC_FULLOPEN|CC_RGBINIT;
    if(!ChooseColorW(&chooser))return color;
    COLORREF r=chooser.rgbResult;
    return RGB(GetBValue(r),GetGValue(r),GetRValue(r));
}
int bd_font_pick(wchar_t *dest,int cap) {
    LOGFONTW lf={0};
    wcscpy_s(lf.lfFaceName,LF_FACESIZE,*family?family:L"Segoe UI");
    lf.lfHeight=-px(15);
    CHOOSEFONTW chooser={0};
    chooser.lStructSize=sizeof(chooser);
    chooser.hwndOwner=bd_window();
    chooser.lpLogFont=&lf;
    chooser.Flags=CF_SCREENFONTS|CF_INITTOLOGFONTSTRUCT|CF_NOSIZESEL|CF_NOSTYLESEL|CF_NOVERTFONTS|CF_FORCEFONTEXIST;
    if(!ChooseFontW(&chooser)||wcslen(lf.lfFaceName)>=(size_t)cap)return 0;
    wcscpy_s(dest,cap,lf.lfFaceName);
    return (int)wcslen(dest);
}
int bd_theme_pick(wchar_t *dest,int cap,int save) {
    OPENFILENAMEW chooser={0};
    chooser.lStructSize=sizeof(chooser);
    chooser.hwndOwner=bd_window();
    chooser.lpstrTitle=save?L"Export BloodDrop theme":L"Import BloodDrop theme";
    chooser.lpstrFilter=L"BloodDrop theme (*.json)\0*.json\0";
    chooser.lpstrDefExt=L"json";
    chooser.lpstrFile=dest;
    chooser.nMaxFile=cap;
    chooser.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT|
        (save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
    if(save?GetSaveFileNameW(&chooser):GetOpenFileNameW(&chooser))return (int)wcslen(dest);
    return 0;
}
