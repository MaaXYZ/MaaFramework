#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>

#include <fcntl.h>
#include <unistd.h>
#include <wayland-server.h>

#include "MaaControlUnit/LinuxControlUnitAPI.h"
#include "weston-output-capture-server.h"

namespace
{
constexpr int kHeight = 2;
constexpr int kInitialWidth = 2;
constexpr int kNewWidth = 3;
constexpr uint32_t kDrmXrgb8888 = 0x34325258;
constexpr uint32_t kPixel = 0x00993311;
constexpr uint32_t kXbgrPixel = 0x00113399;
constexpr uint16_t kRgb565Pixel = 0x041f;

struct Server
{
    uint32_t shm_format = WL_SHM_FORMAT_XRGB8888;
    bool oversized_output = false;
    int sources = 0;
    int requests = 0;
    int pools = 0;
    wl_resource* previous_buffer = nullptr;
};

void require(bool success, const char* message)
{
    if (!success) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

void destroy(wl_client*, wl_resource* resource)
{
    wl_resource_destroy(resource);
}

void capture_frame(wl_client*, wl_resource* source, wl_resource* resource)
{
    auto& server = *static_cast<Server*>(wl_resource_get_user_data(source));
    const int request = ++server.requests;
    const int width = request == 1 ? kInitialWidth : kNewWidth;
    const bool rgb565 = server.shm_format == WL_SHM_FORMAT_RGB565;
    const int stride = rgb565 ? (width * 2 + 3) & ~3 : width * 4;
    auto* buffer = wl_shm_buffer_get(resource);
    require(buffer && wl_shm_buffer_get_width(buffer) == width && wl_shm_buffer_get_height(buffer) == kHeight, "wrong buffer size");
    require(wl_shm_buffer_get_format(buffer) == server.shm_format && wl_shm_buffer_get_stride(buffer) == stride, "wrong buffer layout");
    require(server.sources == (request < 4 ? 1 : 2), "capture did not use the expected connection");
    if (request == 1) {
        weston_capture_source_v1_send_size(source, kNewWidth, kHeight);
        weston_capture_source_v1_send_retry(source);
        return;
    }
    if (request == 3) {
        require(resource == server.previous_buffer, "capture replaced a compatible buffer");
        return; // Force the client to time out with a capture still pending.
    }
    server.previous_buffer = resource;
    wl_shm_buffer_begin_access(buffer);
    if (rgb565) {
        std::fill_n(static_cast<uint16_t*>(wl_shm_buffer_get_data(buffer)), stride / 2 * kHeight, kRgb565Pixel);
    }
    else {
        const uint32_t pixel = server.shm_format == WL_SHM_FORMAT_XBGR8888 ? kXbgrPixel : kPixel;
        std::fill_n(static_cast<uint32_t*>(wl_shm_buffer_get_data(buffer)), width * kHeight, pixel);
    }
    wl_shm_buffer_end_access(buffer);
    weston_capture_source_v1_send_complete(source);
}

void create_source(wl_client* client, wl_resource* manager, wl_resource*, uint32_t source_type, uint32_t id)
{
    require(source_type == WESTON_CAPTURE_V1_SOURCE_FRAMEBUFFER, "wrong capture source");
    auto* server = static_cast<Server*>(wl_resource_get_user_data(manager));
    const int width = ++server->sources == 1 ? kInitialWidth : kNewWidth;
    auto* source = wl_resource_create(client, &weston_capture_source_v1_interface, 1, id);
    static constexpr struct weston_capture_source_v1_interface kSource { .destroy = destroy, .capture = capture_frame };
    wl_resource_set_implementation(source, &kSource, server, nullptr);
    const uint32_t drm_format = server->shm_format == WL_SHM_FORMAT_XRGB8888 ? kDrmXrgb8888 : server->shm_format;
    weston_capture_source_v1_send_format(source, drm_format);
    constexpr int kOversizedDimension = 8193;
    weston_capture_source_v1_send_size(
        source,
        server->oversized_output ? kOversizedDimension : width,
        server->oversized_output ? kOversizedDimension : kHeight);
}

void bind_manager(wl_client* client, void* data, uint32_t version, uint32_t id)
{
    auto* manager = wl_resource_create(client, &weston_capture_v1_interface, version, id);
    static constexpr struct weston_capture_v1_interface kManager { .destroy = destroy, .create = create_source };
    wl_resource_set_implementation(manager, &kManager, data, nullptr);
}

void check_pool_fd(void* data, wl_protocol_logger_type direction, const wl_protocol_logger_message* message)
{
    if (direction != WL_PROTOCOL_LOGGER_REQUEST || std::string_view(message->message->name) != "create_pool"
        || std::string_view(wl_resource_get_class(message->resource)) != "wl_shm") {
        return;
    }
    auto& server = *static_cast<Server*>(data);
    require(!server.oversized_output, "oversized Weston output requested a shared-memory pool");
    const int fd = message->arguments[1].h;
    const int seals = fcntl(fd, F_GET_SEALS);
    require(seals >= 0 && (seals & F_SEAL_SHRINK), "shared capture buffer is missing its shrink seal");
    require(ftruncate(fd, 0) == -1 && errno == EPERM, "shared capture buffer can be truncated");
    ++server.pools;
}

void check_frame(const cv::Mat& frame, bool rgb565)
{
    require(frame.cols == kNewWidth && frame.rows == kHeight && frame.type() == CV_8UC3, "wrong captured frame shape");
    const cv::Vec3b expected = rgb565 ? cv::Vec3b(248, 128, 0) : cv::Vec3b(0x11, 0x33, 0x99);
    require(frame.at<cv::Vec3b>(0, 0) == expected && frame.at<cv::Vec3b>(1, 0) == expected, "wrong captured BGR pixels");
}
} // namespace

int main(int argc, char** argv)
{
    const std::string_view variant = argc == 2 ? argv[1] : "";
    const bool use_default = variant == "--default-socket";
    char runtime_path[] = "/tmp/maafw-weston-test.XXXXXX";
    const auto remove_runtime = [](char* path) {
        rmdir(path);
    };
    std::unique_ptr<char, decltype(remove_runtime)> runtime(mkdtemp(runtime_path), remove_runtime);
    require(runtime != nullptr && setenv("XDG_RUNTIME_DIR", runtime_path, 1) == 0, "could not create private Wayland directory");
    require(setenv("WAYLAND_SOCKET", "2147483640", 1) == 0, "could not set inherited Wayland descriptor");
    require(setenv("WAYLAND_DISPLAY", use_default ? "capture" : "missing-display", 1) == 0, "could not set the default display");

    Server state;
    state.oversized_output = variant == "--oversized-output";
    if (use_default) {
        state.shm_format = WL_SHM_FORMAT_RGB565;
    }
    else if (variant == "--xbgr") {
        state.shm_format = WL_SHM_FORMAT_XBGR8888;
    }
    std::unique_ptr<wl_display, decltype(&wl_display_destroy)> display(wl_display_create(), wl_display_destroy);
    require(display && wl_display_init_shm(display.get()) == 0, "could not create test compositor");
    if (state.shm_format != WL_SHM_FORMAT_XRGB8888) {
        require(wl_display_add_shm_format(display.get(), state.shm_format) != nullptr, "could not advertise optional format");
    }
    require(wl_display_add_socket(display.get(), "capture") == 0, "could not open test Wayland socket");
    const auto bind_output = [](wl_client* client, void*, uint32_t version, uint32_t id) {
        wl_resource_create(client, &wl_output_interface, version, id);
    };
    require(wl_global_create(display.get(), &wl_output_interface, 1, nullptr, bind_output) != nullptr, "could not advertise output");
    require(
        wl_global_create(display.get(), &weston_capture_v1_interface, 1, &state, bind_manager) != nullptr,
        "could not advertise capture");
    std::unique_ptr<wl_protocol_logger, decltype(&wl_protocol_logger_destroy)> logger(
        wl_display_add_protocol_logger(display.get(), check_pool_fd, &state),
        wl_protocol_logger_destroy);
    require(logger != nullptr, "could not inspect the capture buffer descriptors");

    std::jthread compositor([&display](std::stop_token stop) {
        auto* loop = wl_display_get_event_loop(display.get());
        while (!stop.stop_requested()) {
            wl_event_loop_dispatch(loop, 10);
            wl_display_flush_clients(display.get());
        }
        wl_display_destroy_clients(display.get());
    });

    using Unit = std::remove_pointer_t<MaaLinuxControlUnitHandle>;
    const char* config = use_default ? R"({"screencap_method":8,"input_method":0})"
                                     : R"({"screencap_method":8,"input_method":0,"weston_socket_path":"capture"})";
    std::unique_ptr<Unit, decltype(&MaaLinuxControlUnitDestroy)> capture(MaaLinuxControlUnitCreate(config), MaaLinuxControlUnitDestroy);
    if (state.oversized_output) {
        require(capture && !capture->connect(), "oversized Weston output was accepted");
        compositor.request_stop();
        compositor.join();
        require(state.sources == 1, "compositor did not advertise the oversized output");
        return 0;
    }
    require(capture && capture->connect(), "could not connect to the named Weston socket");
    std::string uuid;
    require(capture->request_uuid(uuid) && uuid == std::string("weston:") + runtime_path + "/capture_-1", "wrong capture endpoint UUID");
    cv::Mat frame;
    require(capture->screencap(frame), "capture did not retry after resize");
    check_frame(frame, use_default);
    require(!capture->screencap(frame), "pending capture did not time out");
    require(setenv("WAYLAND_DISPLAY", "different-display", 1) == 0, "could not change the default display");
    require(capture->screencap(frame), "capture did not reconnect after timeout");
    check_frame(frame, use_default);
    capture.reset();
    compositor.request_stop();
    compositor.join();
    require(state.pools == 3, "wrong number of shared memory allocations");
}
