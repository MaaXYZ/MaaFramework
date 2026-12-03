#include "WestonScreencap.h"

#include <algorithm>
#include <cstdlib>
#include <optional>

#include "Screencap/ShmFormat.h"

#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
// Allow 8K and ultrawide layouts while bounding each shared buffer to 256 MiB.
constexpr int kMaxCapturePixels = 64 * 1024 * 1024;

bool source_is_v2(const weston_capture_source_v1* source)
{
    return wl_proxy_get_version(reinterpret_cast<struct wl_proxy*>(const_cast<weston_capture_source_v1*>(source))) >= 2;
}
}

WestonScreencap::WestonScreencap(std::shared_ptr<WaylandClient> client)
    : client_(std::move(client))
    , manager_(client_->get_weston_capture_manager())
    , shm_(client_->get_shm())
    , output_(client_->get_output())
{
}

std::string WestonScreencap::resolve_socket_path(std::string_view name)
{
    if (name.empty()) {
        const char* display = std::getenv("WAYLAND_DISPLAY");
        name = display && *display ? display : "wayland-0";
    }
    if (name.starts_with('/')) {
        return std::string(name);
    }
    const char* runtime_dir = std::getenv("XDG_RUNTIME_DIR");
    if (!runtime_dir || *runtime_dir != '/') {
        LogError << "XDG_RUNTIME_DIR is required for a relative Weston socket name" << VAR(name);
        return {};
    }
    return std::string(runtime_dir) + '/' + std::string(name);
}

bool WestonScreencap::init()
{
    if (!manager_ || !shm_ || !output_) {
        LogError << "Compositor doesn't support required wayland protocols";
        return false;
    }

    source_.reset(weston_capture_v1_create(manager_.get(), output_.get(), WESTON_CAPTURE_V1_SOURCE_FRAMEBUFFER));
    if (!source_) {
        LogError << "Failed to create Weston capture source";
        return false;
    }

    // The source advertises DRM fourccs, which only differ from wl_shm
    // formats for the legacy ARGB8888 / XRGB8888 values; translation happens
    // when a format is selected in prepare_buffer().
    source_listener_ = weston_capture_source_v1_listener {
        .format =
            [](void* data, weston_capture_source_v1* source, uint32_t format) {
                const auto self = static_cast<WestonScreencap*>(data);
                if (source_is_v2(source)) {
                    // v2 sends a whole batch of formats terminated by
                    // formats_done; collect and promote on done.
                    self->pending_formats_.push_back(format);
                }
                else {
                    // v1 delivers the one and only usable format.
                    self->capture_formats_ = { format };
                }
            },
        .size =
            [](void* data, weston_capture_source_v1*, int32_t width, int32_t height) {
                const auto self = static_cast<WestonScreencap*>(data);
                self->capture_width_ = width;
                self->capture_height_ = height;
            },
        .complete =
            [](void* data, weston_capture_source_v1*) {
                static_cast<WestonScreencap*>(data)->result_ = CaptureResult::complete;
            },
        .retry =
            [](void* data, weston_capture_source_v1*) {
                static_cast<WestonScreencap*>(data)->result_ = CaptureResult::retry;
            },
        .failed =
            [](void* data, weston_capture_source_v1*, const char* message) {
                LogError << "Weston capture failed:" << (message ? message : "no reason provided");
                static_cast<WestonScreencap*>(data)->result_ = CaptureResult::failed;
            },
        .formats_done =
            [](void* data, weston_capture_source_v1*) {
                const auto self = static_cast<WestonScreencap*>(data);
                // The batch is re-sent as a whole when formats change, so
                // replace the active list instead of appending.
                self->capture_formats_ = std::move(self->pending_formats_);
                self->pending_formats_.clear();
                self->formats_done_ = true;
            },
    };
    weston_capture_source_v1_add_listener(source_.get(), &source_listener_, this);

    formats_done_ = false;
    pending_formats_.clear();
    capture_formats_.clear();
    capture_width_ = 0;
    capture_height_ = 0;

    const bool v2 = source_is_v2(source_.get());
    if (!wait_until(*client_, kConstraintsTimeoutSec, [this, v2] {
            return capture_width_ > 0 && capture_height_ > 0 && !capture_formats_.empty() && (!v2 || formats_done_);
        }))
    {
        LogError << "Weston did not advertise a capture buffer layout";
        reset();
        return false;
    }

    return prepare_buffer();
}

bool WestonScreencap::prepare_buffer()
{
    const bool format_compatible =
        std::ranges::any_of(capture_formats_, [this](uint32_t drm_format) { return drm_to_shm_format(drm_format) == buffer_format_; });
    if (buffer_obj_ && format_compatible && buffer_width_ == capture_width_ && buffer_height_ == capture_height_) {
        return true;
    }

    // Pick the first advertised format both this unit and the compositor's
    // wl_shm support. An unsupported wl_shm format would abort the connection
    // with a protocol error instead of failing one capture.
    std::optional<ShmFormatInfo> format;
    for (uint32_t drm_format : capture_formats_) {
        const uint32_t shm_format = drm_to_shm_format(drm_format);
        if (!client_->shm_supports_format(shm_format)) {
            continue;
        }
        format = lookup_shm_format(shm_format);
        if (format.has_value()) {
            buffer_format_ = shm_format;
            break;
        }
    }
    if (!format.has_value()) {
        LogError << "No supported Weston capture format" << VAR(capture_formats_.size());
        return false;
    }
    if (capture_width_ <= 0 || capture_height_ <= 0 || capture_width_ > kMaxCapturePixels / capture_height_) {
        LogError << "Invalid Weston capture dimensions" << VAR(capture_width_) << VAR(capture_height_);
        return false;
    }

    const int stride = (capture_width_ * format->bpp() + 3) & ~3;
    // Seal the memfd against shrinking so a misbehaving compositor cannot
    // shrink the mapping under our feet while we read captured frames.
    auto memory = std::make_unique<MemfdBuffer>(stride * capture_height_, MemfdBuffer::Protection::SealShrink);
    if (!memory->available()) {
        return false;
    }
    std::unique_ptr<wl_shm_pool> pool(wl_shm_create_pool(shm_.get(), memory->fd(), memory->size()));
    if (!pool) {
        return false;
    }
    std::unique_ptr<wl_buffer> new_buffer(
        wl_shm_pool_create_buffer(pool.get(), 0, capture_width_, capture_height_, stride, buffer_format_));
    if (!new_buffer) {
        return false;
    }

    buffer_obj_ = std::move(new_buffer);
    buffer_ = std::move(memory);
    buffer_width_ = capture_width_;
    buffer_height_ = capture_height_;
    buffer_stride_ = stride;
    buffer_cv_type_ = format->cv_type;
    return true;
}

void WestonScreencap::reset()
{
    buffer_obj_.reset();
    buffer_.reset();
    source_.reset();
}

bool WestonScreencap::screencap(cv::Mat& image)
{
    if (!client_->connected()) {
        return false;
    }
    if (!source_ && !init()) {
        return false;
    }

    while (true) {
        if (!prepare_buffer()) {
            reset();
            return false;
        }
        result_ = CaptureResult::pending;
        weston_capture_source_v1_capture(source_.get(), buffer_obj_.get());
        if (!wait_until(*client_, kFrameTimeoutSec, [this] { return result_ != CaptureResult::pending; })) {
            LogError << "Weston capture did not complete";
            reset();
            return false;
        }
        if (result_ == CaptureResult::complete) {
            break;
        }
        if (result_ == CaptureResult::failed) {
            reset();
            return false;
        }
        // retry: the source changed its advertised layout (e.g. during a
        // resize); loop with a fresh buffer built from the new layout.
    }

    cv::Mat raw(buffer_height_, buffer_width_, buffer_cv_type_, buffer_->ptr(), buffer_stride_);
    if (!convert_shm_buffer(raw, buffer_format_, image)) {
        return false;
    }
    return true;
}

MAA_CTRL_UNIT_NS_END
