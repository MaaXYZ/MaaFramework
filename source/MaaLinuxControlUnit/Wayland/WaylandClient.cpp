#include "WaylandClient.h"

#include <algorithm>
#include <cerrno>

#include <poll.h>

#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

WaylandClient::WaylandClient()
{
}

WaylandClient::~WaylandClient()
{
    close();
}

bool WaylandClient::connect(const std::filesystem::path& socket_path, uint32_t requirements)
{
    if (socket_path_ != socket_path) {
        LogInfo << "Closing old socket" << socket_path_;
        close();
        socket_path_ = socket_path;
    }
    requirements_ = requirements;

    return open();
}

bool WaylandClient::connected()
{
    return connected_;
}

bool WaylandClient::open()
{
    LogInfo << "Connecting to socket" << VAR(socket_path_);
    if (display_) {
        // If we already have a display object, report the current connection state.
        return connected_;
    }

    display_.reset(wl_display_connect(socket_path_.c_str()));
    if (!display_) {
        LogError << "Failed to connect wayland socket " << VAR(socket_path_);
        return false;
    }

    if (!bind_protocol()) {
        LogError << "Failed to bind protocols";
        close();
        return false;
    }
    connected_ = true;

    return true;
}

void WaylandClient::close()
{
    connected_ = false;

    // Release protocol objects first, then disconnect display.
    pointer_manager_.reset();
    keyboard_manager_.reset();
    weston_capture_manager_.reset();
    ext_capture_manager_.reset();
    ext_source_manager_.reset();
    screencopy_manager_.reset();
    seat_.reset();
    shm_.reset();
    shm_formats_.clear();
    output_.reset();
    registry_.reset();
    display_.reset();

    LogInfo << "Closing the wayland socket";
}

bool WaylandClient::bind_protocol()
{
    registry_.reset(wl_display_get_registry(display_.get()));
    if (!registry_) {
        LogError << "Failed to get registry";
        return false;
    }

    registry_listener_.global = [](void* data, struct wl_registry* registry, uint32_t id, const char* interface, uint32_t version) {
        const auto self = static_cast<WaylandClient*>(data);

#define BIND(interface_type, global_member)                                                                     \
    if (std::string_view(interface) == #interface_type) {                                                       \
        LogDebug << "Bind protocol" << VAR(interface);                                                          \
        self->global_member.reset(                                                                              \
            static_cast<interface_type*>(wl_registry_bind(registry, id, &interface_type##_interface, version)), \
            std::default_delete<interface_type> { });                                                           \
        return;                                                                                                 \
    }

        BIND(wl_output, output_);
        BIND(wl_shm, shm_);
        BIND(wl_seat, seat_);
        BIND(zwlr_screencopy_manager_v1, screencopy_manager_);
        BIND(ext_output_image_capture_source_manager_v1, ext_source_manager_);
        BIND(ext_image_copy_capture_manager_v1, ext_capture_manager_);
        BIND(weston_capture_v1, weston_capture_manager_);
        BIND(zwp_virtual_keyboard_manager_v1, keyboard_manager_);
        BIND(zwlr_virtual_pointer_manager_v1, pointer_manager_);

#undef BIND
    };
    registry_listener_.global_remove =
        []([[maybe_unused]] void* data, [[maybe_unused]] struct wl_registry* registry, [[maybe_unused]] uint32_t name) {
            // nop
        };
    wl_registry_add_listener(registry_.get(), &registry_listener_, this);
    if (!process_requests()) {
        return false;
    }
    if (!output_ && !shm_) {
        LogError << "Compositor doesn't support wayland core protocol";
        return false;
    }
    if (requirements_ & (WlProtocolRequirement_WlrScreencopy | WlProtocolRequirement_ExtImageCapture)) {
        // Both screencap units create the capture source from wl_output and
        // the frame buffer from wl_shm, so either requirement makes each
        // global mandatory; a missing one would otherwise surface later as a
        // null proxy passed to the protocol.
        if (!output_ || !shm_) {
            LogError << "Compositor doesn't support wl_output / wl_shm protocol";
            return false;
        }
    }
    if (requirements_ & WlProtocolRequirement_WlrScreencopy) {
        if (!screencopy_manager_) {
            LogError << "Compositor doesn't support wlr_screencopy_unstable_v1 protocol";
            return false;
        }
    }
    if (requirements_ & WlProtocolRequirement_ExtImageCapture) {
        if (!ext_source_manager_ || !ext_capture_manager_) {
            LogError << "Compositor doesn't support ext_image_capture_source_v1 / ext_image_copy_capture_v1 protocol";
            return false;
        }
    }
    if (requirements_ & WlProtocolRequirement_WestonCapture) {
        if (!output_ || !shm_ || !weston_capture_manager_) {
            LogError << "Compositor doesn't support wl_output / wl_shm / weston_capture_v1 protocol";
            return false;
        }
        collect_shm_formats();
    }
    if (requirements_ & WlProtocolRequirement_VirtualKeyboard) {
        if (!keyboard_manager_) {
            LogError << "Compositor doesn't support virtual_keyboard_unstable_v1 protocol";
            return false;
        }
    }
    if (requirements_ & WlProtocolRequirement_VirtualPointer) {
        if (!pointer_manager_) {
            LogError << "Compositor doesn't support wlr_virtual_pointer_unstable_v1 protocol";
            return false;
        }
    }

    return true;
}

void WaylandClient::collect_shm_formats()
{
    // weston_capture_source_v1 dictates a single DRM format per source; the
    // buffer must be created through wl_shm with that format, so record what
    // the compositor actually advertises and let the screencap verify support
    // before attaching a buffer (an unsupported format would kill the
    // connection with a protocol error instead of failing one capture).
    shm_listener_.format = [](void* data, wl_shm*, uint32_t format) {
        auto& formats = static_cast<WaylandClient*>(data)->shm_formats_;
        if (std::ranges::find(formats, format) == formats.end()) {
            formats.push_back(format);
        }
    };
    wl_shm_add_listener(shm_.get(), &shm_listener_, this);
    process_requests();
}

bool WaylandClient::process_requests() const
{
    if (const int result = wl_display_roundtrip(display_.get()); result == -1) {
        LogError << "Failed to process requests";
        return false;
    }

    return true;
}

bool WaylandClient::process_requests(int timeout_ms) const
{
    if (!display_) {
        return false;
    }

    while (wl_display_prepare_read(display_.get()) != 0) {
        if (wl_display_dispatch_pending(display_.get()) == -1) {
            LogError << "Failed to dispatch pending requests" << VAR(errno);
            return false;
        }
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    short events = POLLIN;
    while (true) {
        // EAGAIN only means the socket buffer is full; watch for writability
        // and retry the flush once the compositor has drained it, so pending
        // capture / sync requests actually reach the compositor.
        if (wl_display_flush(display_.get()) == -1) {
            if (errno != EAGAIN) {
                wl_display_cancel_read(display_.get());
                LogError << "Failed to flush requests" << VAR(errno);
                return false;
            }
            events |= POLLOUT;
        }
        else {
            events &= ~POLLOUT;
        }

        const auto remain_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (remain_ms <= 0) {
            wl_display_cancel_read(display_.get());
            return false; // timed out
        }

        pollfd pfd { .fd = wl_display_get_fd(display_.get()), .events = events, .revents = 0 };
        int ret = 0;
        do {
            ret = ::poll(&pfd, 1, static_cast<int>(remain_ms));
        } while (ret == -1 && errno == EINTR);
        if (ret <= 0) {
            wl_display_cancel_read(display_.get());
            return false; // timed out, or poll failed
        }

        if (pfd.revents & (POLLERR | POLLNVAL)) {
            wl_display_cancel_read(display_.get());
            LogError << "Socket error while polling" << VAR(pfd.revents);
            return false;
        }

        if (pfd.revents & (POLLIN | POLLHUP)) {
            break;
        }
        // Only POLLOUT: the socket is writable again, retry the flush with
        // whatever time is left on the same deadline.
    }

    if (wl_display_read_events(display_.get()) == -1) {
        LogError << "Failed to read events" << VAR(errno);
        return false;
    }
    if (wl_display_dispatch_pending(display_.get()) == -1) {
        LogError << "Failed to dispatch requests" << VAR(errno);
        return false;
    }

    return true;
}

bool WaylandClient::sync(int timeout_sec) const
{
    if (!display_) {
        return false;
    }

    bool done = false;
    std::unique_ptr<wl_callback> callback(wl_display_sync(display_.get()));
    if (!callback) {
        return false;
    }
    wl_callback_listener listener = { };
    listener.done = [](void* data, wl_callback*, uint32_t) { *static_cast<bool*>(data) = true; };
    wl_callback_add_listener(callback.get(), &listener, &done);

    if (!wait_until(*this, timeout_sec, [&done] { return done; })) {
        LogError << "Timed out or failed waiting for compositor sync";
        return false;
    }
    return true;
}

std::shared_ptr<zwlr_screencopy_manager_v1> WaylandClient::get_screencopy_manager()
{
    std::shared_ptr p(screencopy_manager_);
    return p;
}

std::shared_ptr<ext_output_image_capture_source_manager_v1> WaylandClient::get_ext_image_source_manager()
{
    std::shared_ptr p(ext_source_manager_);
    return p;
}

std::shared_ptr<ext_image_copy_capture_manager_v1> WaylandClient::get_ext_image_copy_manager()
{
    std::shared_ptr p(ext_capture_manager_);
    return p;
}

std::shared_ptr<weston_capture_v1> WaylandClient::get_weston_capture_manager()
{
    std::shared_ptr p(weston_capture_manager_);
    return p;
}

std::shared_ptr<zwlr_virtual_pointer_manager_v1> WaylandClient::get_virtual_pointer_manager()
{
    std::shared_ptr p(pointer_manager_);
    return p;
}

std::shared_ptr<zwp_virtual_keyboard_manager_v1> WaylandClient::get_virtual_keyboard_manager()
{
    std::shared_ptr p(keyboard_manager_);
    return p;
}

std::shared_ptr<wl_shm> WaylandClient::get_shm()
{
    std::shared_ptr p(shm_);
    return p;
}

bool WaylandClient::shm_supports_format(uint32_t format) const
{
    return std::ranges::find(shm_formats_, format) != shm_formats_.end();
}

std::shared_ptr<wl_seat> WaylandClient::get_seat()
{
    std::shared_ptr p(seat_);
    return p;
}

std::shared_ptr<wl_output> WaylandClient::get_output()
{
    std::shared_ptr p(output_);
    return p;
}

MAA_CTRL_UNIT_NS_END
