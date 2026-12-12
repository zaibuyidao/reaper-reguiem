#include "artwork.hpp"
#include <dlfcn.h>
#include <cstddef>

namespace covers {
namespace {
// Use the desktop's pixbuf codecs when installed. Keep the extension loadable
// on minimal systems that have no GTK development or runtime packages.
struct Pixbuf {
    void* lib=dlopen("libgdk_pixbuf-2.0.so.0",RTLD_LAZY|RTLD_LOCAL);
    using Property=int(*)(void*);
    template<class T>T symbol(const char* name){return lib?reinterpret_cast<T>(dlsym(lib,name)):nullptr;}
    using Stream=void*(*)(const void*,ptrdiff_t,void(*)(void*));
    using Load=void*(*)(void*,int,int,int,void*,void*);
    Stream stream=symbol<Stream>("g_memory_input_stream_new_from_data");
    Load load=symbol<Load>("gdk_pixbuf_new_from_stream_at_scale");
    Property width=symbol<Property>("gdk_pixbuf_get_width"),height=symbol<Property>("gdk_pixbuf_get_height");
    Property stride=symbol<Property>("gdk_pixbuf_get_rowstride"),channels=symbol<Property>("gdk_pixbuf_get_n_channels");
    unsigned char* (*pixels)(void*)=symbol<decltype(pixels)>("gdk_pixbuf_get_pixels");
    void (*release)(void*)=symbol<decltype(release)>("g_object_unref");
    ~Pixbuf(){if(lib)dlclose(lib);}
};
}
Picture decode(const std::vector<unsigned char>& bytes) {
    static Pixbuf api;
    if(!api.stream || !api.load || !api.width || !api.height || !api.stride ||
       !api.channels || !api.pixels || !api.release)return {};
    using Object=std::unique_ptr<void,decltype(api.release)>;
    Object stream(api.stream(bytes.data(),bytes.size(),nullptr),api.release);
    if(!stream)return {};
    Object frame(api.load(stream.get(),edge,edge,1,nullptr,nullptr),api.release);
    if(!frame)return {};
    int w=api.width(frame.get()),h=api.height(frame.get()),n=api.channels(frame.get());
    auto p=api.pixels(frame.get());
    int stride=api.stride(frame.get());
    if(!p || (n!=3 && n!=4) || w<1 || h<1 || w>edge || h>edge || stride<w*n)return {};
    auto result=std::make_shared<Image>();
    result->w=w;result->h=h;result->pixels.resize(w*h);
    for(int y=0;y<h;++y)for(int x=0;x<w;++x) {
        auto rgb=p+y*stride+x*n;
        unsigned a=n==4?rgb[3]:255;
        result->pixels[y*w+x]=(a<<24)|((rgb[0]*a/255)<<16)|((rgb[1]*a/255)<<8)|(rgb[2]*a/255);
    }
    return result;
}
void paint(HDC dc,const Image& image,RECT bounds,int header) {
    auto r=fitCell(bounds,image.w,image.h);
    int top=std::max(header,int(r.top));
    if(r.right<=r.left || r.bottom<=top)return;
    int skip=image.h*(top-r.top)/(r.bottom-r.top);
    StretchBltFromMem(dc,r.left,top,r.right-r.left,r.bottom-top,
                      image.pixels.data()+skip*image.w,image.w,image.h-skip,image.w);
}
}
