// 맥의 빌드에서 picture_file.cpp 대신 들어간다: 그림은 ImageIO 로, 파일은 Finder 의 창으로
#include "../picture_file.h"
#include "../words.h"

#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <algorithm>

namespace mc {
namespace {
CGImageRef imageOf(const Image& i, bool opaque) {  // 놓아야 한다
    const CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    const CFDataRef data = CFDataCreate(nullptr, i.rgba.data(), CFIndex(i.rgba.size()));
    const CGDataProviderRef from = CGDataProviderCreateWithCFData(data);
    const CGImageRef out = CGImageCreate(std::size_t(i.width), std::size_t(i.height), 8, 32, std::size_t(i.width) * 4, space, CGBitmapInfo(opaque ? kCGImageAlphaNoneSkipLast : kCGImageAlphaLast), from, nullptr, true, kCGRenderingIntentDefault);
    return CGDataProviderRelease(from), CFRelease(data), CGColorSpaceRelease(space), out;
}
}  // namespace

std::optional<Image> decodePicture(const Bytes& data, int width, int height) {
    @autoreleasepool {
        NSData* raw = [NSData dataWithBytesNoCopy:const_cast<std::uint8_t*>(data.data()) length:data.size() freeWhenDone:NO];
        const CGImageSourceRef source = CGImageSourceCreateWithData((__bridge CFDataRef)raw, nullptr);
        const CGImageRef image = source ? CGImageSourceCreateImageAtIndex(source, 0, nullptr) : nullptr;
        if (source) CFRelease(source);
        if (!image) return {};
        std::size_t w = CGImageGetWidth(image), h = CGImageGetHeight(image);
        if (!w || !h || w > 16384 || h > 16384) return CGImageRelease(image), std::nullopt;
        const double k = std::min({1.0, double(width) / double(w), double(height) / double(h)});
        w = std::max<std::size_t>(1, std::size_t(double(w) * k)), h = std::max<std::size_t>(1, std::size_t(double(h) * k));
        Image out;
        out.width = int(w), out.height = int(h), out.rgba.assign(w * h * 4, 0);
        const CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        const CGContextRef to = CGBitmapContextCreate(out.rgba.data(), w, h, 8, w * 4, space, CGBitmapInfo(kCGImageAlphaPremultipliedLast));
        CGColorSpaceRelease(space);
        if (!to) return CGImageRelease(image), std::nullopt;
        CGContextSetInterpolationQuality(to, kCGInterpolationHigh), CGContextDrawImage(to, CGRectMake(0, 0, CGFloat(w), CGFloat(h)), image);
        CGContextRelease(to), CGImageRelease(image);
        for (std::size_t i = 0; i < out.rgba.size(); i += 4)  // 알파를 곱해 둔 것을 되돌린다
            if (const int a = out.rgba[i + 3]; a && a < 255) for (std::size_t c = 0; c < 3; c++) out.rgba[i + c] = std::uint8_t(std::min(255, (out.rgba[i + c] * 255 + a / 2) / a));
        return out;
    }
}

std::optional<std::string> encodePicture(const Image& image, bool jpeg, int quality, int width) {
    if (image.width < 1 || image.height < 1) return {};
    @autoreleasepool {
        CGImageRef from = imageOf(image, true);
        if (!from) return {};
        const int w = std::min(image.width, std::max(1, width)), h = std::max(1, int(std::int64_t(image.height) * w / image.width));
        if (w != image.width) {
            const CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            const CGContextRef to = CGBitmapContextCreate(nullptr, std::size_t(w), std::size_t(h), 8, 0, space, CGBitmapInfo(kCGImageAlphaNoneSkipLast));
            CGContextSetInterpolationQuality(to, kCGInterpolationHigh), CGContextDrawImage(to, CGRectMake(0, 0, w, h), from);
            CGImageRelease(from), from = CGBitmapContextCreateImage(to);
            CGContextRelease(to), CGColorSpaceRelease(space);
        }
        NSMutableData* out = [NSMutableData data];
        const CGImageDestinationRef to = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)out, (__bridge CFStringRef)(jpeg ? UTTypeJPEG : UTTypePNG).identifier, 1, nullptr);
        if (!to) return CGImageRelease(from), std::nullopt;
        NSDictionary* how = @{(__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(quality / 100.0)};
        CGImageDestinationAddImage(to, from, (__bridge CFDictionaryRef)how);
        const bool done = CGImageDestinationFinalize(to);
        CFRelease(to), CGImageRelease(from);
        if (!done) return {};
        return std::string(static_cast<const char*>(out.bytes), out.length);
    }
}

bool copyPicture(const Image& image) {
    @autoreleasepool {
        const CGImageRef from = imageOf(image, false);
        if (!from) return false;
        NSImage* made = [[NSImage alloc] initWithCGImage:from size:NSZeroSize];
        CGImageRelease(from);
        NSPasteboard* board = NSPasteboard.generalPasteboard;
        [board clearContents];
        return [board writeObjects:@[made]];
    }
}

std::optional<std::filesystem::path> chooseFile(void* window, Ask what, const std::string& name) {
    @autoreleasepool {
        NSArray<UTType*>* kinds = what == Ask::Picture ? @[UTTypeImage] : what == Ask::Skin ? @[UTTypePNG] : what == Ask::Addon ? @[[UTType typeWithFilenameExtension:@"eqa"]] : @[UTTypeZIP];
        NSSavePanel* panel = what == Ask::SaveZip ? [NSSavePanel savePanel] : [NSOpenPanel openPanel];
        panel.allowedContentTypes = kinds;
        if (what == Ask::SaveZip) panel.nameFieldStringValue = [NSString stringWithUTF8String:name.c_str()];
        const bool chosen = [panel runModal] == NSModalResponseOK && panel.URL.fileSystemRepresentation;
        if (window) [(__bridge NSWindow*)window makeKeyAndOrderFront:nil];
        return chosen ? std::optional(std::filesystem::path(panel.URL.fileSystemRepresentation)) : std::nullopt;
    }
}
}  // namespace mc
