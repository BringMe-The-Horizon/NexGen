#pragma once
#include <Surface.h>
#include <algorithm>
#include <cwchar>
// YRpp supplies the four legacy connection point interfaces itself.
#define __IEnumConnections_INTERFACE_DEFINED__
#define __IConnectionPoint_INTERFACE_DEFINED__
#define __IEnumConnectionPoints_INTERFACE_DEFINED__
#define __IConnectionPointContainer_INTERFACE_DEFINED__
#include <initguid.h>
#include <wincodec.h>

// Local presentation only. Read the room setting once, never write simulation
// state or consume keyboard events. Available_Money includes spendable ore.
namespace nxfunds {
inline bool enabled() {
    static const bool show = [] {
        auto v = nxini::lower(nxini::read("Settings","NexGenShowMoney","false",".\\spawn.ini"));
        bool on = v=="true" || v=="yes" || v=="1" || v=="on";
        nxlog("NFUNDS enabled=%d", int(on));
        return on;
    }();
    return show;
}
inline int available(HouseClass* h) {
    using Available = int (__stdcall*)(const void*);
    return reinterpret_cast<Available>(0x4F6990U)(reinterpret_cast<const BYTE*>(h)+0x24U);
}
inline bool participant(HouseClass* h) {
    return h && h->Type && h->Type->Multiplay && !h->Type->MultiplayPassive &&
        !h->IsObserver() && unsigned(h->ArrayIndex)<32;
}
struct Row {
    int funds;
    COLORREF color;
    std::wstring name;
    nxdialogue::Nation nation;
    std::wstring country;
};
// Use the lobby's own icons. Missing artwork leaves the country name intact.
struct Flag {
    enum { W=20,H=13 };
    DWORD pixels[W*H]{};
    bool ready=false;
    void load(const wchar_t* name) {
        const auto path=std::wstring(L".\\Resources\\")+name+L"icon.png";
        IWICImagingFactory* factory=nullptr;
        IWICBitmapDecoder* decoder=nullptr;
        IWICBitmapFrameDecode* frame=nullptr;
        IWICBitmapScaler* scale=nullptr;
        IWICFormatConverter* rgba=nullptr;
        ready=SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                    IID_IWICImagingFactory,reinterpret_cast<void**>(&factory))) &&
            SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder)) &&
            SUCCEEDED(decoder->GetFrame(0,&frame)) && SUCCEEDED(factory->CreateBitmapScaler(&scale)) &&
            SUCCEEDED(scale->Initialize(frame,W,H,WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(factory->CreateFormatConverter(&rgba)) &&
            SUCCEEDED(rgba->Initialize(scale,GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)) &&
            SUCCEEDED(rgba->CopyPixels(nullptr,4*W,sizeof(pixels),reinterpret_cast<BYTE*>(pixels)));
        if(rgba)rgba->Release();
        if(scale)scale->Release();
        if(frame)frame->Release();
        if(decoder)decoder->Release();
        if(factory)factory->Release();
    }
};
struct Flags {
    Flag list[nxdialogue::Unknown+1];
    Flags() {
        const wchar_t* files[]={L"America",L"Korea",L"France",L"Germany",L"Great Britain",
            L"Libya",L"Iraq",L"Cuba",L"Russia",L"Yuri"};
        static_assert(sizeof(files)/sizeof(*files)==nxdialogue::Unknown);
        auto init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        if(SUCCEEDED(init) || init==RPC_E_CHANGED_MODE)
            for(int i=0;i<nxdialogue::Unknown;++i)list[i].load(files[i]);
        if(SUCCEEDED(init))CoUninitialize();
    }
};
inline std::vector<Row> collect() {
    std::vector<Row> rows;
    auto* houses = HouseClass::Array.get();
    if (!houses || !houses->Items) return rows;
    for (int i=0; i<houses->Count && rows.size()<8; ++i) {
        auto* h = houses->Items[i];
        if (!participant(h)) continue;
        auto c = h->Color;
        std::wstring name(h->UIName, wcsnlen(h->UIName,21));
        if (name.empty()) name = h->IsHumanPlayer ? L"玩家" : L"电脑";
        const auto nation=nxdialogue::country(h->Type->ID);
        wchar_t label[64]{};
        if(nation!=nxdialogue::Unknown)
            MultiByteToWideChar(CP_UTF8,0,nxdialogue::countries[nation].zh,-1,label,64);
        else if(h->Type->UIName && *h->Type->UIName)
            wcsncpy(label,h->Type->UIName,63);
        else MultiByteToWideChar(CP_ACP,0,h->Type->ID,-1,label,64);
        rows.push_back({available(h),RGB(c.R,c.G,c.B),name,nation,label});
    }
    return rows;
}
inline std::wstring balance(int funds) {
    auto s=std::to_wstring(funds);
    for (int p=int(s.size())-3; p>(funds<0 ? 1 : 0); p-=3) s.insert(p,1,L',');
    return s;
}

// Cache the raster, not game objects. GDI runs only when rebuilding the panel.
// Pixel values in the dark backing retain a quarter of the terrain under them.
struct Panel {
    int width=0, height=0, viewWidth=0;
    DWORD sampled=0;
    std::vector<WORD> pixels;
    std::vector<Row> rows;
    void update(int vw) {
        auto now=GetTickCount();
        if (viewWidth==vw && now-sampled<120) return;
        auto next=collect();
        bool same=next.size()==rows.size() && viewWidth==vw && !pixels.empty();
        for (size_t i=0; same && i<next.size(); ++i) {
            auto& a=rows[i]; auto& b=next[i];
            same=a.funds==b.funds && a.name==b.name && a.country==b.country && a.nation==b.nation && a.color==b.color;
        }
        sampled=now;
        if (same) return;
        rows=std::move(next);
        viewWidth=vw;
        pixels.clear();
        if (rows.empty()) return;
        const bool narrow=vw<900;
        const int unit=narrow?19:22;
        const int size=narrow?12:14;
        const int pad=6;
        width=narrow?207:246;
        height=int(rows.size())*unit+4;
        static const Flags flags;
        HDC dc=CreateCompatibleDC(nullptr);
        if (!dc) return;
        BITMAPINFO info{};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=width;
        info.bmiHeader.biHeight=-height;
        info.bmiHeader.biPlanes=1;
        info.bmiHeader.biBitCount=32;
        void* bits=nullptr;
        auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if (!bitmap) { DeleteDC(dc); return; }
        auto old=SelectObject(dc,bitmap);
        SetBkMode(dc,TRANSPARENT);
        auto makeFont=[](int height,int weight,const wchar_t* face) {
            return CreateFontW(-height,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,face);
        };
        auto normal=makeFont(size,FW_BOLD,L"Microsoft YaHei UI");
        auto country=makeFont(size,FW_NORMAL,L"Microsoft YaHei UI");
        auto money=makeFont(size+2,FW_BOLD,L"Arial");
        auto oldFont=SelectObject(dc,normal);
        auto box=[&](int x,int y,int w,int h,COLORREF color) {
            RECT r{x,y,x+w,y+h};
            SetDCBrushColor(dc,color);
            FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        };
        auto text=[&](const std::wstring& str,HFONT font,int l,int y,int r,int h,COLORREF color,UINT align=DT_LEFT) {
            RECT rect{l,y,r,y+h};
            SelectObject(dc,font);
            SetTextColor(dc,color);
            DrawTextW(dc,str.c_str(),int(str.size()),&rect,align|DT_NOPREFIX|DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER);
        };
        box(0,0,width,height,RGB(9,10,13));
        const int edge=width-pad;
        const int left=pad+Flag::W+5;
        const int player=left+size*3+5;
        int y=2;
        for (auto& r:rows) {
            const auto value=balance(r.funds);
            SelectObject(dc,money);
            SIZE measure{};
            GetTextExtentPoint32W(dc,value.c_str(),int(value.size()),&measure);
            int number=edge-(std::max)(narrow?44:55,int(measure.cx)+1);
            auto tint=[](BYTE c){return 68+int(c)*187/255;};
            const auto color=RGB(tint(GetRValue(r.color)),tint(GetGValue(r.color)),tint(GetBValue(r.color)));
            box(0,y,2,unit-1,r.color);
            text(r.country,country,left,y,player-2,unit,RGB(228,226,211));
            text(r.name,normal,player,y,number-4,unit,color);
            text(value,money,number,y,edge,unit,RGB(255,242,169),DT_RIGHT);
            y+=unit;
        }
        GdiFlush();
        for(size_t k=0;k<rows.size();++k) {
            const auto& flag=flags.list[rows[k].nation];
            if(!flag.ready)continue;
            int top=2+int(k)*unit+(unit-Flag::H)/2;
            for(int j=0;j<Flag::H;++j)for(int i=0;i<Flag::W;++i){
                auto pixel=flag.pixels[j*Flag::W+i];
                if((pixel>>24)>100)static_cast<DWORD*>(bits)[(top+j)*width+pad+i]=pixel;
            }
        }
        pixels.resize(width*height);
        auto* rgb=static_cast<const DWORD*>(bits);
        for (size_t i=0; i<pixels.size(); ++i) {
            DWORD v=rgb[i];
            pixels[i]=WORD(((v>>8)&0xf800)|((v>>5)&0x7e0)|((v>>3)&31));
        }
        SelectObject(dc,oldFont); SelectObject(dc,old);
        DeleteObject(normal); DeleteObject(country); DeleteObject(money);
        DeleteObject(bitmap); DeleteDC(dc);
    }
    void draw() {
        auto* screen=DSurface::Composite.get();
        auto view=DSurface::ViewBounds.get();
        if (!screen || view.X<0 || view.Y<0 || view.Width<400 || view.Height<300 ||
            view.Width>screen->Width-view.X || view.Height>screen->Height-view.Y) return;
        update(view.Width);
        if (pixels.empty() || width>view.Width-12 || height>view.Height-12) return;
        int x=view.X+view.Width-width-4;
        int y=view.Y+4;
        // Engine MSVC Surface slots, independent of MinGW destructor layout.
        auto** vt=*reinterpret_cast<void***>(screen);
        using Query=int (__thiscall*)(void*);
        using Lock=BYTE* (__thiscall*)(void*,int,int);
        using Unlock=bool (__thiscall*)(void*);
        if (reinterpret_cast<Query>(vt[0x70/4])(screen)!=2) return;
        auto* base=reinterpret_cast<Lock>(vt[0x5C/4])(screen,0,0);
        if (!base) return;
        int pitch=reinterpret_cast<Query>(vt[0x74/4])(screen);
        if (pitch>=2*screen->Width && pitch<=65536) {
            auto* src=pixels.data();
            for(int j=0;j<height;++j) {
                auto* dst=reinterpret_cast<WORD*>(base+(y+j)*pitch)+x;
                for(int i=0;i<width;++i) {
                    WORD color=*src++;
                    // 3/4 dark panel + 1/4 background in RGB565. Opaque text and faction chips.
                    if ((color & 0xc618)==0)
                        color=WORD(color-((color>>2)&0x39e7)+((dst[i]>>2)&0x39e7));
                    dst[i]=color;
                }
            }
        }
        reinterpret_cast<Unlock>(vt[0x60/4])(screen);
    }
};
} // namespace nxfunds

DEFINE_HOOK(0x4F4583, NexGen_ZFundsDraw, 0x6) {
    if (nxfunds::enabled()) {
        static nxfunds::Panel panel;
        panel.draw();
    }
    return 0;
}

// The native Tab dialog already updates each row at opening and on its own
// timer. Use the house passed for this specific row (the local player is
// reordered). Extend the kills label into unused space on its right.
// WW_STATIC_SETTEXT consumes the existing 100-wchar local string below.
DEFINE_HOOK(0x6585D5, NexGen_ZFundsTab, 0x7) {
    if (!nxfunds::enabled()) return 0;
    auto* regs=static_cast<NxSyringeRegs*>(R);
    auto* h=*reinterpret_cast<HouseClass**>(regs->esp+0xF4);
    auto label=reinterpret_cast<HWND>(regs->edi);
    const int id=GetDlgCtrlID(label);
    if (!nxfunds::participant(h) || id<0x419 || id>0x420) return 0;

    auto dlg=GetParent(label);
    auto header=GetDlgItem(dlg,0x422);
    if (!header) return 0;
    auto widen=[&](HWND item) {
        RECT cell{}, dialog{};
        if (!GetWindowRect(item,&cell) || !GetClientRect(dlg,&dialog)) return;
        POINT origin{cell.left,cell.top};
        ScreenToClient(dlg,&origin);
        int width=dialog.right-origin.x-12;
        if (width>cell.right-cell.left)
            SetWindowPos(item,nullptr,0,0,width,cell.bottom-cell.top,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    };
    widen(label);
    if (id==0x419) {
        widen(header);
        SendMessageA(header,WW_STATIC_SETTEXT,0,reinterpret_cast<LPARAM>(L"摧毁数      金钱"));
    }
    auto* text=reinterpret_cast<wchar_t*>(regs->esp+0x20);
    size_t n=wcsnlen(text,100);
    if (n>10) return 0;
    std::wstring extra((std::max)(2,18-2*int(n)),L' ');
    extra+=nxfunds::balance(nxfunds::available(h));
    if (n+extra.size()<100) std::wmemcpy(text+n,extra.c_str(),extra.size()+1);
    return 0;
}
