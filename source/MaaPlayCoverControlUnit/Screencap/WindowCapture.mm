#include "Manager/PlayCoverControlUnitMgr.h"

#include <chrono>
#include <condition_variable>
#include <mutex>

#include "Client/PlayToolsClient.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/NoWarningCV.hpp"

#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include <mach/mach_time.h>

using namespace std::chrono_literals;

@interface MaaPlayCoverOutput : NSObject <SCStreamOutput, SCStreamDelegate>
- (void)stop;
- (bool)read:(cv::Mat&)image size:(cv::Size)size;
@end

@implementation MaaPlayCoverOutput {
    std::mutex _mutex;
    std::condition_variable _ready;
    id _latest;
    uint64_t _display_time;
    bool _stopped;
}

- (void)stop
{
    std::lock_guard lock(_mutex);
    _stopped = true;
    _latest = nil;
    _ready.notify_one();
}

- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error
{
    LogWarn << "PlayCover window capture stopped" << error.localizedDescription.UTF8String;
    [self stop];
}

- (void)stream:(SCStream*)stream didOutputSampleBuffer:(CMSampleBufferRef)sample ofType:(SCStreamOutputType)type
{
    if (type != SCStreamOutputTypeScreen || !CMSampleBufferIsValid(sample)) {
        return;
    }
    NSArray* attachments = (__bridge NSArray*)CMSampleBufferGetSampleAttachmentsArray(sample, false);
    NSDictionary* info = attachments.firstObject;
    NSNumber* status = info[SCStreamFrameInfoStatus];
    if (!status || status.integerValue == SCFrameStatusStarted || status.integerValue == SCFrameStatusIdle) {
        return;
    }
    std::lock_guard lock(_mutex);
    if (_stopped) {
        return;
    }
    // Only complete frames replace the cache. Blank or suspended windows invalidate it.
    _latest = status.integerValue == SCFrameStatusComplete ? (__bridge id)CMSampleBufferGetImageBuffer(sample) : nil;
    NSNumber* time = info[SCStreamFrameInfoDisplayTime];
    _display_time = time ? time.unsignedLongLongValue : mach_absolute_time();
    _ready.notify_one();
}

- (bool)read:(cv::Mat&)image size:(cv::Size)size
{
    // A recent frame may predate the last touch. Allow two frames before reusing static content.
    const auto requested = mach_absolute_time();
    std::unique_lock lock(_mutex);
    _ready.wait_for(lock, _latest ? 34ms : 2500ms, [&] { return _stopped || _display_time >= requested; });
    if (!_latest || _stopped) {
        return false;
    }
    __attribute__((objc_precise_lifetime)) id frame = _latest;
    lock.unlock();

    auto buffer = (__bridge CVPixelBufferRef)frame;
    const int width = static_cast<int>(CVPixelBufferGetWidth(buffer));
    const int height = static_cast<int>(CVPixelBufferGetHeight(buffer));
    if (width != size.width || height < size.height || CVPixelBufferGetPixelFormatType(buffer) != kCVPixelFormatType_32BGRA
        || CVPixelBufferLockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) {
        return false;
    }
    // Crop the scaled title bar in window pixels. Desktop coordinates change when the window moves.
    auto* base = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(buffer));
    const auto unlock = [](CVPixelBufferRef pixel) { CVPixelBufferUnlockBaseAddress(pixel, kCVPixelBufferLock_ReadOnly); };
    std::unique_ptr<__CVBuffer, decltype(unlock)> lock_guard(buffer, unlock);
    if (!base) {
        return false;
    }
    const auto stride = CVPixelBufferGetBytesPerRow(buffer);
    cv::Mat raw(size, CV_8UC4, base + (height - size.height) * stride, stride);
    cv::cvtColor(raw, image, cv::COLOR_BGRA2BGR);
    return true;
}
@end

MAA_CTRL_UNIT_NS_BEGIN

using Clock = std::chrono::steady_clock;

namespace
{
SCWindow* find_window(const PlayToolsClient::WindowInfo& window)
{
    // Initialize CoreGraphics before constructing a filter in a command-line host.
    if (!CGMainDisplayID()) {
        return nil;
    }
    __block SCShareableContent* content = nil;
    auto done = dispatch_semaphore_create(0);
    [SCShareableContent getShareableContentWithCompletionHandler:^(SCShareableContent* value, NSError*) {
        content = value;
        dispatch_semaphore_signal(done);
    }];
    if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC))) {
        return nil;
    }
    NSString* suffix = [NSString stringWithFormat:@"[localhost:%u]", window.port];
    SCWindow* match = nil;
    for (SCWindow* candidate in content.windows) {
        const char* bundle = candidate.owningApplication.bundleIdentifier.UTF8String;
        if (!bundle || window.bundle_id != bundle || ![candidate.title hasSuffix:suffix]) {
            continue;
        }
        if (match) {
            return nil;
        }
        match = candidate;
    }
    return match;
}
} // namespace

struct PlayCoverControlUnitMgr::WindowStream
{
    PlayToolsClient::WindowInfo window;
    CGWindowID id = 0;
    Clock::time_point checked;
    MaaPlayCoverOutput* output = [MaaPlayCoverOutput new];
    SCStream* stream = nil;

    ~WindowStream()
    {
        [output stop];
        [stream stopCaptureWithCompletionHandler:nil];
    }

    bool start(SCWindow* target)
    {
        id = target.windowID;
        auto filter = [[SCContentFilter alloc] initWithDesktopIndependentWindow:target];
        if (!filter) {
            return false;
        }
        auto config = [SCStreamConfiguration new];
        config.width = window.width;
        config.height = window.height + window.title_height;
        config.scalesToFit = YES;
        config.pixelFormat = kCVPixelFormatType_32BGRA;
        config.colorSpaceName = kCGColorSpaceSRGB;
        config.minimumFrameInterval = CMTimeMake(1, 60);
        config.showsCursor = NO;
        if (@available(macOS 14.0, *)) {
            config.ignoreShadowsSingleWindow = YES;
        }
        auto receiver = output;
        stream = [[SCStream alloc] initWithFilter:filter configuration:config delegate:receiver];
        auto queue = dispatch_queue_create("MaaFramework.PlayCoverCapture", DISPATCH_QUEUE_SERIAL);
        NSError* error = nil;
        if (![stream addStreamOutput:receiver type:SCStreamOutputTypeScreen sampleHandlerQueue:queue error:&error]) {
            LogError << "Failed to add PlayCover stream output" << error.localizedDescription.UTF8String;
            return false;
        }
        [stream startCaptureWithCompletionHandler:^(NSError* start_error) {
            if (start_error) {
                LogWarn << "PlayCover stream failed" << start_error.localizedDescription.UTF8String;
                [receiver stop];
            }
        }];
        LogInfo << "PlayCover ScreenCaptureKit" << target.windowID << VAR(window.port) << VAR(window.width) << VAR(window.height)
                << VAR(window.title_height);
        return true;
    }
};

bool PlayCoverControlUnitMgr::capture_window(cv::Mat& image)
{
    @autoreleasepool {
        if (!stream_ && !CGPreflightScreenCaptureAccess()) {
            if (!warned_permission_) {
                LogWarn << "PlayCover: grant Screen Recording access to use ScreenCaptureKit; using PlayTools";
                warned_permission_ = true;
            }
            return false;
        }
        PlayToolsClient::WindowInfo window;
        if (!client_->window_info(window)) {
            stream_.reset();
            return false;
        }
        // Fullscreen transitions can replace a window without changing its geometry.
        const bool changed = !stream_ || stream_->window != window;
        if (changed || Clock::now() - stream_->checked >= 1s) {
            SCWindow* target = find_window(window);
            if (!target) {
                stream_.reset();
                return false;
            }
            if (changed || stream_->id != target.windowID) {
                stream_ = std::make_shared<WindowStream>();
                stream_->window = window;
                if (!stream_->start(target)) {
                    stream_.reset();
                    return false;
                }
            }
            stream_->checked = Clock::now();
        }
        if ([stream_->output read:image size:cv::Size(window.width, window.height)]) {
            return true;
        }
        stream_.reset();
        return false;
    }
}

MAA_CTRL_UNIT_NS_END
