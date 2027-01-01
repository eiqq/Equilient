// 맥의 빌드에서만: 통역 헤더 가운데 맥의 창 프로그램(AppKit)이 있어야 하는 것
#include <windows.h>

#import <AppKit/AppKit.h>

HWND GetForegroundWindow() { return NSApp.active ? (__bridge HWND)NSApp.keyWindow : nullptr; }
int SHFileOperationW(SHFILEOPSTRUCTW* job) {
    @autoreleasepool {
        job->fAnyOperationsAborted = FALSE;
        if (job->wFunc != FO_DELETE || !(job->fFlags & FOF_ALLOWUNDO)) return 1;
        NSURL* at = [NSURL fileURLWithPath:[NSString stringWithUTF8String:WinPath(job->pFrom).c_str()]];
        return [NSFileManager.defaultManager trashItemAtURL:at resultingItemURL:nil error:nil] ? 0 : 1;
    }
}
int MessageBoxW(HWND, const WinPath& text, const WinPath& title, UINT kind) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSAlert* box = [NSAlert new];
        box.messageText = [NSString stringWithUTF8String:title.c_str()], box.informativeText = [NSString stringWithUTF8String:text.c_str()];
        box.alertStyle = kind & MB_ICONERROR ? NSAlertStyleCritical : NSAlertStyleInformational;
        return [box runModal] == NSAlertFirstButtonReturn ? 1 : 2;
    }
}
