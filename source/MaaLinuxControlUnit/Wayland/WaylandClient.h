#pragma once
#include <algorithm>
#include <chrono>

#include "Common/Conf.h"
#include "WaylandHelper.h"
#include "filesystem"

MAA_CTRL_UNIT_NS_BEGIN

// Protocols required by the selected backends. WaylandClient only treats a
// global as mandatory when its bit is set, so compositors that dropped
// wlr-screencopy in favour of ext-image-copy-capture can still connect.
enum WlProtocolRequirement : uint32_t
{
    WlProtocolRequirement_None = 0,
    WlProtocolRequirement_WlrScreencopy = 1 << 0,
    WlProtocolRequirement_ExtImageCapture = 1 << 1,
    WlProtocolRequirement_VirtualKeyboard = 1 << 2,
    WlProtocolRequirement_VirtualPointer = 1 << 3,
    WlProtocolRequirement_WestonCapture = 1 << 4,
};

class WaylandClient
{
public:
    WaylandClient();
    ~WaylandClient();

    WaylandClient(const WaylandClient&) = delete;
    WaylandClient& operator=(const WaylandClient&) = delete;

    bool connect(const std::filesystem::path& socket_path, uint32_t requirements);
    bool connected();
    bool process_requests() const;
    // Bounded variant: waits up to timeout_ms for events, then dispatches them.
    // Returns false on a display error or when the timeout expired.
    bool process_requests(int timeout_ms) const;
    // Bounded replacement for the blocking roundtrip: waits up to timeout_sec
    // for the compositor to ack a sync request. Returns false on timeout or
    // display error.
    bool sync(int timeout_sec) const;

    // Processes wayland events until pred holds or timeout_sec expires, so a
    // stalled compositor fails the operation instead of blocking the caller forever.
    template <typename Pred>
    bool wait_until(int timeout_sec, Pred pred) const
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_sec);
        while (!pred()) {
            const auto remain = deadline - std::chrono::steady_clock::now();
            if (remain <= std::chrono::steady_clock::duration::zero()) {
                return false;
            }
            const auto remain_ms = std::max(1, static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(remain).count()));
            if (!process_requests(remain_ms)) {
                return false;
            }
        }
        return true;
    }

    void close();

    std::shared_ptr<zwlr_screencopy_manager_v1> get_screencopy_manager();
    std::shared_ptr<ext_output_image_capture_source_manager_v1> get_ext_image_source_manager();
    std::shared_ptr<ext_image_copy_capture_manager_v1> get_ext_image_copy_manager();
    std::shared_ptr<weston_capture_v1> get_weston_capture_manager();
    std::shared_ptr<zwlr_virtual_pointer_manager_v1> get_virtual_pointer_manager();
    std::shared_ptr<zwp_virtual_keyboard_manager_v1> get_virtual_keyboard_manager();
    std::shared_ptr<wl_shm> get_shm();
    // Formats advertised by the compositor's wl_shm global. Only collected
    // when WestonCapture is required: weston_capture_source_v1 dictates a
    // single DRM format, so its buffer creation must verify wl_shm support
    // first instead of failing the whole connection on an unsupported format.
    bool shm_supports_format(uint32_t format) const;
    std::shared_ptr<wl_seat> get_seat();
    std::shared_ptr<wl_output> get_output();

private:
    bool open();
    bool bind_protocol();
    void collect_shm_formats();

private:
    std::filesystem::path socket_path_;
    uint32_t requirements_ = WlProtocolRequirement_None;
    bool connected_ = false;

    wl_registry_listener registry_listener_ = { };
    wl_shm_listener shm_listener_ = { };

    // Registry objects
    std::unique_ptr<wl_display> display_;
    std::unique_ptr<wl_registry> registry_;
    std::shared_ptr<wl_output> output_;
    std::shared_ptr<wl_shm> shm_;
    std::vector<uint32_t> shm_formats_;
    std::shared_ptr<wl_seat> seat_;
    std::shared_ptr<zwlr_screencopy_manager_v1> screencopy_manager_;
    std::shared_ptr<ext_output_image_capture_source_manager_v1> ext_source_manager_;
    std::shared_ptr<ext_image_copy_capture_manager_v1> ext_capture_manager_;
    std::shared_ptr<weston_capture_v1> weston_capture_manager_;
    std::shared_ptr<zwlr_virtual_pointer_manager_v1> pointer_manager_;
    std::shared_ptr<zwp_virtual_keyboard_manager_v1> keyboard_manager_;
};

// Compositor stall timeouts: expiry means the compositor is stalling or
// withholding the expected event, so fail instead of blocking forever.
constexpr int kConstraintsTimeoutSec = 3;
constexpr int kFrameTimeoutSec = 3;
constexpr int kSyncTimeoutSec = 3;

MAA_CTRL_UNIT_NS_END
