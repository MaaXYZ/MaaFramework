#include "WestonScreencap.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "Base/MemfdBuffer.h"
#include "MaaUtils/Logger.h"
#include "Wayland/WaylandHelper.h"
#include "weston-output-capture.h"

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
using Clock = std::chrono::steady_clock;
constexpr auto kTimeout = std::chrono::seconds(2);

// The format event uses DRM fourcc. wl_shm uses special values for AR24 and XR24.
constexpr uint32_t fourcc(char a, char b, char c, char d)
{
    return uint32_t(a) | (uint32_t(b) << 8) | (uint32_t(c) << 16) | (uint32_t(d) << 24);
}

std::unique_ptr<wl_display> connect_display(const std::string& path)
{
    sockaddr_un address {};
    if (!path.starts_with('/') || path.size() >= sizeof(address.sun_path) || path.find('\0') != std::string::npos) {
        return {};
    }
    address.sun_family = AF_UNIX;
    std::ranges::copy(path, address.sun_path);

    // A named socket is reconnectable. wl_display_connect would consume an inherited WAYLAND_SOCKET instead.
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        return {};
    }
    if (connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0) {
        close(fd);
        return {};
    }
    return std::unique_ptr<wl_display>(wl_display_connect_to_fd(fd));
}
}

struct WestonScreencap::Connection
{
    enum class CaptureResult
    {
        pending,
        complete,
        retry,
        failed,
    };

    struct Layout
    {
        uint32_t format = 0;
        int width = 0;
        int height = 0;

        bool operator==(const Layout&) const = default;
    };

    bool open(const std::string& socket_path);
    bool screencap(cv::Mat& image);
    bool prepare_buffer();

    bool dispatch_until(const auto& done, Clock::time_point deadline);

    std::unique_ptr<wl_display> display;
    std::unique_ptr<wl_output> output;
    std::unique_ptr<wl_shm> shm;
    std::unique_ptr<weston_capture_v1, decltype(&weston_capture_v1_destroy)> manager { nullptr, weston_capture_v1_destroy };
    std::unique_ptr<MemfdBuffer> buffer;
    std::unique_ptr<wl_buffer> wl_buffer_obj;
    std::unique_ptr<weston_capture_source_v1, decltype(&weston_capture_source_v1_destroy)> source { nullptr,
                                                                                                    weston_capture_source_v1_destroy };
    Layout layout;
    Layout buffer_layout;
    std::vector<uint32_t> shm_formats;
    int buffer_stride = 0;
    int buffer_type = 0;
    int color_conversion = 0;
    CaptureResult result = CaptureResult::pending;
};

bool WestonScreencap::Connection::open(const std::string& socket_path)
{
    display = connect_display(socket_path);
    if (!display) {
        LogError << "Failed to connect to Weston" << VAR(socket_path);
        return false;
    }

    std::unique_ptr<wl_registry> registry_handle(wl_display_get_registry(display.get()));
    if (!registry_handle) {
        return false;
    }
    static constexpr wl_shm_listener kShmListener {
        .format = [](void* data, wl_shm*, uint32_t format) { static_cast<Connection*>(data)->shm_formats.push_back(format); },
    };
    static constexpr wl_registry_listener kRegistryListener {
        .global =
            [](void* data, wl_registry* registry, uint32_t id, const char* name, uint32_t) {
                auto& self = *static_cast<Connection*>(data);
                const std::string_view interface(name);
                if (interface == wl_output_interface.name && !self.output) {
                    self.output.reset(static_cast<wl_output*>(wl_registry_bind(registry, id, &wl_output_interface, 1)));
                }
                if (interface == wl_shm_interface.name && !self.shm) {
                    self.shm.reset(static_cast<wl_shm*>(wl_registry_bind(registry, id, &wl_shm_interface, 1)));
                    if (self.shm) {
                        wl_shm_add_listener(self.shm.get(), &kShmListener, &self);
                    }
                }
                if (interface == weston_capture_v1_interface.name && !self.manager) {
                    self.manager.reset(static_cast<weston_capture_v1*>(wl_registry_bind(registry, id, &weston_capture_v1_interface, 1)));
                }
            },
        .global_remove = [](void*, wl_registry*, uint32_t) {},
    };
    wl_registry_add_listener(registry_handle.get(), &kRegistryListener, this);

    const auto deadline = Clock::now() + kTimeout;
    bool registry_ready = false;
    std::unique_ptr<wl_callback, decltype(&wl_callback_destroy)> sync(wl_display_sync(display.get()), wl_callback_destroy);
    if (!sync) {
        return false;
    }
    static constexpr wl_callback_listener kSyncListener {
        .done = [](void* data, wl_callback*, uint32_t) { *static_cast<bool*>(data) = true; },
    };
    wl_callback_add_listener(sync.get(), &kSyncListener, &registry_ready);
    if (!dispatch_until([&registry_ready]() { return registry_ready; }, deadline) || !output || !shm || !manager) {
        LogError << "Weston output, shared memory or capture protocol unavailable";
        return false;
    }

    source.reset(weston_capture_v1_create(manager.get(), output.get(), WESTON_CAPTURE_V1_SOURCE_FRAMEBUFFER));
    if (!source) {
        return false;
    }
    static constexpr weston_capture_source_v1_listener kSourceListener {
        .format = [](void* data, weston_capture_source_v1*, uint32_t format) { static_cast<Connection*>(data)->layout.format = format; },
        .size =
            [](void* data, weston_capture_source_v1*, int32_t width, int32_t height) {
                auto& self = *static_cast<Connection*>(data);
                self.layout.width = width;
                self.layout.height = height;
            },
        .complete = [](void* data, weston_capture_source_v1*) { static_cast<Connection*>(data)->result = CaptureResult::complete; },
        .retry = [](void* data, weston_capture_source_v1*) { static_cast<Connection*>(data)->result = CaptureResult::retry; },
        .failed =
            [](void* data, weston_capture_source_v1*, const char* message) {
                LogError << "Weston capture failed:" << (message ? message : "no reason provided");
                static_cast<Connection*>(data)->result = CaptureResult::failed;
            },
    };
    weston_capture_source_v1_add_listener(source.get(), &kSourceListener, this);
    if (!dispatch_until([this]() { return layout.format != 0 && layout.width > 0 && layout.height > 0; }, deadline)) {
        LogError << "Weston did not advertise a capture buffer layout";
        return false;
    }
    return prepare_buffer();
}

bool WestonScreencap::Connection::dispatch_until(const auto& done, Clock::time_point deadline)
{
    while (wl_display_dispatch_pending(display.get()) >= 0) {
        if (done()) {
            return true;
        }
        const auto remaining = deadline - Clock::now();
        if (remaining <= Clock::duration::zero()) {
            return false;
        }
        if (wl_display_prepare_read(display.get()) != 0) {
            continue;
        }

        pollfd fd { .fd = wl_display_get_fd(display.get()), .events = POLLIN, .revents = 0 };
        if (wl_display_flush(display.get()) < 0) {
            if (errno != EAGAIN) {
                wl_display_cancel_read(display.get());
                return false;
            }
            fd.events |= POLLOUT;
        }
        const int ready = poll(&fd, 1, static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(remaining).count()));
        if (ready > 0 && (fd.revents & POLLIN)) {
            if (wl_display_read_events(display.get()) < 0) {
                return false;
            }
            continue;
        }
        const bool retry = (ready < 0 && errno == EINTR) || (ready > 0 && fd.revents == POLLOUT);
        wl_display_cancel_read(display.get());
        if (!retry) {
            return false;
        }
    }
    return false;
}

bool WestonScreencap::Connection::prepare_buffer()
{
    if (wl_buffer_obj && layout == buffer_layout) {
        return true;
    }

    uint32_t shm_format;
    int conversion = cv::COLOR_BGRA2BGR;
    int type = CV_8UC4;
    int pixel_bytes = 4;
    switch (layout.format) {
    case fourcc('X', 'R', '2', '4'):
        shm_format = WL_SHM_FORMAT_XRGB8888;
        break;
    case fourcc('A', 'R', '2', '4'):
        shm_format = WL_SHM_FORMAT_ARGB8888;
        break;
    case WL_SHM_FORMAT_XBGR8888:
    case WL_SHM_FORMAT_ABGR8888:
        shm_format = layout.format;
        conversion = cv::COLOR_RGBA2BGR;
        break;
    case WL_SHM_FORMAT_RGB565:
        shm_format = layout.format;
        conversion = cv::COLOR_BGR5652BGR;
        type = CV_8UC2;
        pixel_bytes = 2;
        break;
    default:
        LogError << "Unsupported Weston capture format" << layout.format;
        return false;
    }
    if (std::ranges::find(shm_formats, shm_format) == shm_formats.end()) {
        LogError << "Weston did not advertise the required wl_shm capture format" << VAR(shm_format);
        return false;
    }

    constexpr auto kMax = std::numeric_limits<int>::max();
    const int64_t aligned_stride = (static_cast<int64_t>(layout.width) * pixel_bytes + 3) & ~int64_t { 3 };
    if (layout.width <= 0 || layout.height <= 0 || aligned_stride > kMax / layout.height) {
        LogError << "Invalid Weston capture dimensions" << layout.width << layout.height;
        return false;
    }
    const int stride = static_cast<int>(aligned_stride);
    auto memory = std::make_unique<MemfdBuffer>(stride * layout.height, MemfdBuffer::Protection::SealShrink);
    if (!memory->available()) {
        return false;
    }
    std::unique_ptr<wl_shm_pool> pool(wl_shm_create_pool(shm.get(), memory->fd(), memory->size()));
    if (!pool) {
        return false;
    }
    std::unique_ptr<wl_buffer> new_buffer(wl_shm_pool_create_buffer(pool.get(), 0, layout.width, layout.height, stride, shm_format));
    if (!new_buffer) {
        return false;
    }

    wl_buffer_obj = std::move(new_buffer);
    buffer = std::move(memory);
    buffer_layout = layout;
    buffer_stride = stride;
    buffer_type = type;
    color_conversion = conversion;
    return true;
}

bool WestonScreencap::Connection::screencap(cv::Mat& image)
{
    const auto deadline = Clock::now() + kTimeout;
    do {
        if (!prepare_buffer()) {
            return false;
        }
        result = CaptureResult::pending;
        weston_capture_source_v1_capture(source.get(), wl_buffer_obj.get());
        if (!dispatch_until([this]() { return result != CaptureResult::pending; }, deadline)) {
            LogError << "Weston capture did not complete";
            return false;
        }
        if (result == CaptureResult::complete) {
            cv::Mat pixels(buffer_layout.height, buffer_layout.width, buffer_type, buffer->ptr(), buffer_stride);
            cv::cvtColor(pixels, image, color_conversion);
            return true;
        }
    } while (result == CaptureResult::retry && Clock::now() < deadline);
    return false;
}

WestonScreencap::WestonScreencap(std::string socket_path)
    : socket_path_(std::move(socket_path))
{
}

WestonScreencap::~WestonScreencap() = default;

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
    auto connection = std::make_unique<Connection>();
    if (!connection->open(socket_path_)) {
        return false;
    }
    connection_ = std::move(connection);
    return true;
}

bool WestonScreencap::screencap(cv::Mat& image)
{
    if (!connection_ && !init()) {
        return false;
    }
    const bool captured = connection_->screencap(image);
    if (!captured) {
        // Retire any pending request and rediscover the output and layout on the next call.
        connection_.reset();
    }
    return captured;
}

MAA_CTRL_UNIT_NS_END
