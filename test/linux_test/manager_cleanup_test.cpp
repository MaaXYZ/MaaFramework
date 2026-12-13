#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "Backends.h"
#include "Manager/LinuxControlUnitMgr.h"

using namespace MAA_CTRL_UNIT_NS;
using ManagerCleanupTest::state;

namespace
{
void require(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

size_t count_fds()
{
    size_t count = 0;
    for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator("/proc/self/fd")) {
        ++count;
    }
    return count;
}

LinuxControlUnitConfig pipewire_config()
{
    LinuxControlUnitConfig config;
    config.screencap_method = MaaLinuxScreencapMethod_PipeWire;
    config.pw_node_id = 123;
    config.input_method = MaaLinuxInputMethod_UInput;
    return config;
}

LinuxControlUnitConfig wayland_config()
{
    LinuxControlUnitConfig config;
    config.screencap_method = MaaLinuxScreencapMethod_Wlr;
    config.input_method = MaaLinuxInputMethod_Wlr;
    return config;
}

LinuxControlUnitConfig ext_image_config()
{
    LinuxControlUnitConfig config;
    config.screencap_method = MaaLinuxScreencapMethod_ExtImage;
    config.input_method = MaaLinuxInputMethod_UInput;
    return config;
}

void require_disconnected(LinuxControlUnitMgr& manager)
{
    require(!manager.connected(), "failed manager is marked connected");
    require(state.live_resources == 0, "failed connect retains backend resources");
    require(manager.get_features() == MaaControllerFeature_None, "failed manager exposes input features");
    require(!manager.click(0, 0), "failed manager retains callable input");
    cv::Mat image;
    require(!manager.screencap(image), "failed manager retains callable screencap");
}

void test_input_init_failure()
{
    state.init_input = false;
    LinuxControlUnitMgr manager(pipewire_config());
    const auto baseline = count_fds();
    for (int attempt = 0; attempt < 8; ++attempt) {
        require(!manager.connect(), "input failure reported success");
        require_disconnected(manager);
        require(count_fds() == baseline, "input failure retains descriptors");
    }
    require(state.screencap_inits == 8 && state.input_inits == 8, "failure was not injected after capture initialization");
}

void test_screencap_init_failure()
{
    state.init_screencap = false;
    LinuxControlUnitMgr manager(pipewire_config());
    require(!manager.connect(), "screencap failure reported success");
    require_disconnected(manager);
    require(state.input_inits == 0, "input initialized after screencap failure");
}

void test_input_creation_failure()
{
    auto config = pipewire_config();
    config.input_method = -1;
    LinuxControlUnitMgr manager(config);
    require(!manager.connect(), "invalid input method reported success");
    require_disconnected(manager);
    require(state.screencap_inits == 0, "capture initialized after input creation failure");
}

void test_screencap_creation_failure()
{
    auto config = wayland_config();
    config.screencap_method = -1;
    LinuxControlUnitMgr manager(config);
    require(!manager.connect(), "invalid screencap method reported success");
    require_disconnected(manager);
    require(state.wayland_connections == 1, "failure did not follow Wayland creation");
}

void test_wayland_failure_retry()
{
    state.connect_wayland = false;
    LinuxControlUnitMgr manager(wayland_config());
    const auto baseline = count_fds();
    require(!manager.connect(), "Wayland failure reported success");
    require_disconnected(manager);
    require(!manager.connect(), "retry accepted failed Wayland client");
    require_disconnected(manager);
    require(state.wayland_connections == 2, "Wayland failure retry skipped connection");
    require(count_fds() == baseline, "Wayland failure retains descriptors");
    state.connect_wayland = true;
    require(manager.connect(), "Wayland recovery failed");
    require(manager.connected(), "Wayland recovery is marked disconnected");
    require(state.wayland_connections == 3, "Wayland recovery reused a failed client");
}

void test_failure_then_success()
{
    state.init_input = false;
    LinuxControlUnitMgr manager(pipewire_config());
    require(!manager.connect(), "injected failure reported success");
    require_disconnected(manager);
    state.init_input = true;
    require(manager.connect(), "retry did not recover");
    require(manager.connected() && state.live_resources == 2, "successful retry lost resources");
    require(manager.click(0, 0), "successful retry lost input");
}

void test_repeated_success_then_failure()
{
    const auto baseline = count_fds();
    {
        LinuxControlUnitMgr manager(wayland_config());
        for (int attempt = 0; attempt < 8; ++attempt) {
            require(manager.connect(), "repeated connection failed");
            require(state.live_resources == 3, "repeated connection accumulated resources");
            require(count_fds() == baseline + 3, "repeated connection accumulated descriptors");
        }
        state.init_input = false;
        require(!manager.connect(), "reconnect failure reported success");
        require_disconnected(manager);
        require(count_fds() == baseline, "failed reconnect retains descriptors");
    }
    require(state.live_resources == 0, "destructor retains resources after failure");
}

void test_destructor_after_success()
{
    const auto baseline = count_fds();
    {
        LinuxControlUnitMgr manager(wayland_config());
        require(manager.connect(), "connection failed");
        require(state.live_resources == 3, "successful manager released resources early");
    }
    require(state.live_resources == 0, "destructor retains successful connection resources");
    require(count_fds() == baseline, "destructor retains descriptors");
    require(state.events.back() == "destroy wayland", "Wayland destroyed before its consumers");
}

void test_weston_capture()
{
    LinuxControlUnitConfig config;
    config.screencap_method = MaaLinuxScreencapMethod_Weston;
    config.weston_socket_path = "/run/user/1000/wayland-test";
    LinuxControlUnitMgr manager(config);
    require(manager.connect(), "Weston capture failed to connect");
    require(state.wayland_connections == 1, "Weston capture skipped the shared wayland client");
    require(state.screencap_inits == 1, "Weston capture was not initialized");
    require(state.weston_screencap_inits == 1, "manager did not select the Weston capture backend");
    cv::Mat image;
    require(manager.screencap(image), "Weston capture backend not called");
}

void test_ext_image_lifecycle()
{
    const auto baseline = count_fds();
    {
        LinuxControlUnitMgr manager(ext_image_config());
        require(manager.connect(), "ExtImage connection failed");
        require(state.wayland_connections == 1, "ExtImage skipped Wayland client creation");
        require(state.live_resources == 3, "ExtImage manager lost resources");
        cv::Mat image;
        require(manager.screencap(image), "ExtImage screencap failed");
        state.init_screencap = false;
        require(!manager.connect(), "ExtImage reconnect failure reported success");
        require_disconnected(manager);
        require(count_fds() == baseline, "failed ExtImage reconnect retains descriptors");
        state.init_screencap = true;
        require(manager.connect(), "ExtImage recovery failed");
        require(manager.connected() && state.live_resources == 3, "ExtImage retry lost resources");
    }
    require(state.live_resources == 0, "destructor retains ExtImage connection resources");
    require(count_fds() == baseline, "destructor retains ExtImage descriptors");
}

struct TestCase
{
    const char* name;
    void (*run)();
};
} // namespace

int main()
{
    static constexpr TestCase tests[] = {
        { "input init failure", test_input_init_failure },
        { "screencap init failure", test_screencap_init_failure },
        { "input creation failure", test_input_creation_failure },
        { "screencap creation failure", test_screencap_creation_failure },
        { "Wayland failure and retry", test_wayland_failure_retry },
        { "failure then success", test_failure_then_success },
        { "repeated success then failure", test_repeated_success_then_failure },
        { "destructor after success", test_destructor_after_success },
        { "Weston capture", test_weston_capture },
        { "ExtImage lifecycle", test_ext_image_lifecycle },
    };
    for (const auto& test : tests) {
        state = { };
        test.run();
        require(state.live_resources == 0, "test left resources after destruction");
        std::printf("PASS %s\n", test.name);
    }
    return 0;
}
