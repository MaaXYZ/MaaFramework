#include "WindowCapture.h"

#include <chrono>
#include <condition_variable>
#include <mutex>

#include "Client/PlayToolsClient.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/NoWarningCV.hpp"

#import <ScreenCaptureKit/ScreenCaptureKit.h>

using namespace std::chrono_literals;

@interface MaaPlayCoverOutput : NSObject <SCStreamOutput, SCStreamDelegate>
- (void)stop;
- (bool)read:(cv::Mat&)image size:(cv::Size)size;
@end

@implementation MaaPlayCoverOutput {
    std::mutex _mutex;
    std::condition_variable _ready;
    id _latest;
    std::chrono::steady_clock::time_point _updated;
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
    NSNumber* status = attachments.firstObject[SCStreamFrameInfoStatus];
    if (!status) {
        return;
    }

    std::lock_guard lock(_mutex);
    if (_stopped) {
        return;
    }
    switch (status.integerValue) {
    case SCFrameStatusComplete:
    case SCFrameStatusStarted:
        _latest = (__bridge id)CMSampleBufferGetImageBuffer(sample);
        break;
    case SCFrameStatusIdle:
        // A static window has no new pixels. Keep its last complete frame.
        if (!_latest) {
            return;
        }
        break;
    default:
        _latest = nil;
        break;
    }
    _updated = std::chrono::steady_clock::now();
    _ready.notify_one();
}

- (bool)read:(cv::Mat&)image size:(cv::Size)size
{
    // Wait for a fresh sample after an input event, without blocking on a static screen.
    std::unique_lock lock(_mutex);
    const auto previous = _updated;
    if (!_latest || std::chrono::steady_clock::now() - previous > 16ms) {
        _ready.wait_for(lock, _latest ? 34ms : 2500ms, [&] { return _stopped || _updated != previous; });
    }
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

namespace
{
SCWindow* find_window(const PlayToolsClient::WindowInfo& window)
{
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

struct WindowCapture::Stream
{
    PlayToolsClient::WindowInfo window;
    MaaPlayCoverOutput* output = [MaaPlayCoverOutput new];
    SCStream* stream = nil;

    ~Stream()
    {
        [output stop];
        [stream stopCaptureWithCompletionHandler:nil];
    }

    bool start()
    {
        // A command-line host may not have initialized the CoreGraphics display connection.
        if (CGMainDisplayID() == kCGNullDirectDisplay) {
            return false;
        }
        SCWindow* target = find_window(window);
        if (!target) {
            LogWarn << "No unique PlayCover window" << VAR(window.bundle_id) << VAR(window.port);
            return false;
        }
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

WindowCapture::WindowCapture() = default;
WindowCapture::~WindowCapture() = default;

void WindowCapture::reset()
{
    stream_.reset();
}

bool WindowCapture::screencap(PlayToolsClient& client, cv::Mat& image)
{
    @autoreleasepool {
        PlayToolsClient::WindowInfo window;
        if (!stream_ && !CGPreflightScreenCaptureAccess()) {
            if (!warned_permission_) {
                LogWarn << "PlayCover: grant Screen Recording access to use ScreenCaptureKit; using PlayTools";
                warned_permission_ = true;
            }
            return false;
        }
        if (!client.window_info(window)) {
            reset();
            return false;
        }
        if (!stream_ || stream_->window != window) {
            reset();
            auto stream = std::make_unique<Stream>();
            stream->window = window;
            if (!stream->start()) {
                return false;
            }
            stream_ = std::move(stream);
        }
        if (![stream_->output read:image size:cv::Size(window.width, window.height)]) {
            LogWarn << "No usable ScreenCaptureKit frame, falling back to PlayTools";
            reset();
            return false;
        }
        return true;
    }
}

MAA_CTRL_UNIT_NS_END
