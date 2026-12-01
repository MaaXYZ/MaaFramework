#include "WaylandClient.h"

#include <algorithm>
#include <cerrno>
#include <limits>
#include <thread>

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

bool WaylandClient::DisplayConnection::connect(const std::filesystem::path& socket_path)
{
    display_.reset(wl_display_connect(socket_path.c_str()));
    return display_ != nullptr;
}

bool WaylandClient::DisplayConnection::connect_named(std::string_view socket_path, Clock::time_point deadline)
{
    constexpr auto kConnectRetryInterval = std::chrono::milliseconds(10);
    close();

    sockaddr_un address {};
    if (!socket_path.starts_with('/') || socket_path.size() >= sizeof(address.sun_path) || socket_path.find('\0') != std::string::npos) {
        return false;
    }
    address.sun_family = AF_UNIX;
    std::ranges::copy(socket_path, address.sun_path);

    // A named socket is reconnectable. wl_display_connect would consume an inherited WAYLAND_SOCKET instead.
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        return false;
    }
    do {
        if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0) {
            display_.reset(wl_display_connect_to_fd(fd));
            return display_ != nullptr;
        }
        if (errno != EAGAIN) {
            break;
        }
        // Linux leaves the socket unconnected when the listener backlog is full.
        std::this_thread::sleep_until(std::min(deadline, Clock::now() + kConnectRetryInterval));
    } while (Clock::now() < deadline);
    ::close(fd);
    return false;
}

bool WaylandClient::DisplayConnection::dispatch_until(const std::function<bool()>& done, Clock::time_point deadline) const
{
    auto* display = get();
    if (!display) {
        return false;
    }

    constexpr auto kMaxPollWait = std::chrono::milliseconds(std::numeric_limits<int>::max());
    while (wl_display_dispatch_pending(display) >= 0) {
        if (done()) {
            return true;
        }
        const auto now = Clock::now();
        if (deadline <= now) {
            return false;
        }
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now);
        if (wl_display_prepare_read(display) != 0) {
            continue;
        }

        pollfd fd { .fd = wl_display_get_fd(display), .events = POLLIN, .revents = 0 };
        if (wl_display_flush(display) < 0) {
            if (errno != EAGAIN) {
                wl_display_cancel_read(display);
                return false;
            }
            fd.events |= POLLOUT;
        }
        const auto timeout = std::min(remaining, kMaxPollWait);
        const int ready = poll(&fd, 1, static_cast<int>(timeout.count()));
        if (ready > 0 && (fd.revents & POLLIN)) {
            if (wl_display_read_events(display) < 0) {
                return false;
            }
            continue;
        }
        const bool retry = ready == 0 || (ready < 0 && errno == EINTR) || (ready > 0 && fd.revents == POLLOUT);
        wl_display_cancel_read(display);
        if (!retry) {
            return false;
        }
    }
    return false;
}

WaylandClient::WaylandClient()
{
}

WaylandClient::~WaylandClient()
{
    close();
}

bool WaylandClient::connect(const std::filesystem::path& socket_path)
{
    if (socket_path_ != socket_path) {
        LogInfo << "Closing old socket" << socket_path_;
        close();
        socket_path_ = socket_path;
    }

    return open();
}

bool WaylandClient::connected()
{
    return connected_;
}

bool WaylandClient::open()
{
    LogInfo << "Connecting to socket" << VAR(socket_path_);
    if (display_.get()) {
        // If we already have a display object, report the current connection state.
        return connected_;
    }

    if (!display_.connect(socket_path_)) {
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
    screencopy_manager_.reset();
    seat_.reset();
    shm_.reset();
    output_.reset();
    registry_.reset();
    display_.close();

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
    if (!screencopy_manager_) {
        LogError << "Compositor doesn't support wlr_screencopy_unstable_v1 protocol";
        return false;
    }
    if (!keyboard_manager_) {
        LogError << "Compositor doesn't support virtual_keyboard_unstable_v1 protocol";
        return false;
    }
    if (!pointer_manager_) {
        LogError << "Compositor doesn't support wlr_virtual_pointer_unstable_v1 protocol";
        return false;
    }

    return true;
}

bool WaylandClient::process_requests() const
{
    if (const int result = wl_display_roundtrip(display_.get()); result == -1) {
        LogError << "Failed to process requests";
        return false;
    }

    return true;
}

std::shared_ptr<zwlr_screencopy_manager_v1> WaylandClient::get_screencopy_manager()
{
    std::shared_ptr p(screencopy_manager_);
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
