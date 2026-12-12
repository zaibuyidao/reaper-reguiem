#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>
#include "artwork.hpp"

namespace covers {
Picture decode(const std::vector<unsigned char>& bytes) {
    @autoreleasepool {
        auto data=[NSData dataWithBytesNoCopy:const_cast<unsigned char*>(bytes.data()) length:bytes.size() freeWhenDone:NO];
        auto source=CGImageSourceCreateWithData((CFDataRef)data,nullptr);
        if(!source)return {};
        auto options=@{(id)kCGImageSourceCreateThumbnailFromImageAlways:@YES,
                       (id)kCGImageSourceThumbnailMaxPixelSize:@(edge),
                       (id)kCGImageSourceCreateThumbnailWithTransform:@YES};
        auto frame=CGImageSourceCreateThumbnailAtIndex(source,0,(CFDictionaryRef)options);
        CFRelease(source);
        if(!frame)return {};
        auto result=std::make_shared<Image>();
        int w=int(CGImageGetWidth(frame)),h=int(CGImageGetHeight(frame));
        if(w<=0 || h<=0 || w>edge || h>edge){CGImageRelease(frame);return {};}
        result->w=w;result->h=h;result->pixels.resize(w*h);
        auto space=CGColorSpaceCreateDeviceRGB();
        auto dc=CGBitmapContextCreate(result->pixels.data(),w,h,8,w*4,space,
                                       kCGBitmapByteOrder32Little|kCGImageAlphaPremultipliedFirst);
        CGColorSpaceRelease(space);
        if(dc) {
            CGContextDrawImage(dc,CGRectMake(0,0,w,h),frame);
            CGContextRelease(dc);
        }
        CGImageRelease(frame);
        return dc?result:Picture{};
    }
}
}
