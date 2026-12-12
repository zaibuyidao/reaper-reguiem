#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include "artwork.hpp"

namespace covers {
using Microsoft::WRL::ComPtr;
Picture decode(const std::vector<unsigned char>& bytes) {
    struct Apartment {
        HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        ~Apartment(){if(SUCCEEDED(result))CoUninitialize();}
    } apartment;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    UINT w=0,h=0;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
       FAILED(factory->CreateStream(&stream)) ||
       FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()),DWORD(bytes.size()))) ||
       FAILED(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,&decoder)) ||
       FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&w,&h)) ||
       !w || !h || uint64_t(w)*h>64000000)return {};
    auto r=fit(RECT{0,0,edge,edge},w,h);
    auto image=std::make_shared<Image>();
    image->w=r.right-r.left;image->h=r.bottom-r.top;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> output;
    if(FAILED(factory->CreateBitmapScaler(&scaler)) ||
       FAILED(scaler->Initialize(frame.Get(),image->w,image->h,WICBitmapInterpolationModeFant)) ||
       FAILED(factory->CreateFormatConverter(&output)) ||
       FAILED(output->Initialize(scaler.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,
                                 nullptr,0,WICBitmapPaletteTypeCustom)))return {};
    image->pixels.resize(image->w*image->h);
    if(FAILED(output->CopyPixels(nullptr,image->w*4,UINT(image->pixels.size()*4),
                                 reinterpret_cast<BYTE*>(image->pixels.data()))))return {};
    image->opaque=std::all_of(image->pixels.begin(),image->pixels.end(),[](uint32_t p){return p>>24==255;});
    return image;
}
void paint(HDC dc,const Image& image,RECT bounds) {
    auto r=fitCell(bounds,image.w,image.h);
    if(!RectVisible(dc,&r))return;
    BITMAPINFO info{};
    auto& h=info.bmiHeader;
    h.biSize=sizeof(h);h.biWidth=image.w;h.biHeight=-image.h;h.biPlanes=1;h.biBitCount=32;
    if(image.opaque){
        int state=SaveDC(dc);
        if(!state)return;
        SetStretchBltMode(dc,HALFTONE);
        SetBrushOrgEx(dc,0,0,nullptr);
        StretchDIBits(dc,r.left,r.top,r.right-r.left,r.bottom-r.top,0,0,image.w,image.h,
                      image.pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
        RestoreDC(dc,state);
        return;
    }
    void* bits{};
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    if(!bitmap)return;
    memcpy(bits,image.pixels.data(),image.pixels.size()*4);
    auto src=CreateCompatibleDC(dc);
    auto old=SelectObject(src,bitmap);
    AlphaBlend(dc,r.left,r.top,r.right-r.left,r.bottom-r.top,src,0,0,image.w,image.h,
               {AC_SRC_OVER,0,255,AC_SRC_ALPHA});
    SelectObject(src,old);DeleteDC(src);DeleteObject(bitmap);
}
}
