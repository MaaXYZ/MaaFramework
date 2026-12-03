#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "Base/MemfdBuffer.h"
#include "Base/UnitBase.h"
#include "Common/Conf.h"
#include "Wayland/Protocol/weston-output-capture.h"
#include "Wayland/WaylandClient.h"
#include "Wayland/WaylandHelper.h"

MAA_CTRL_UNIT_NS_BEGIN

class WestonScreencap : public ScreencapBase
{
public:
    explicit WestonScreencap(std::shared_ptr<WaylandClient> client);
    virtual ~WestonScreencap() override = default;

    // Resolves a socket name to an absolute path: an absolute name is used
    // as-is, a relative one is resolved under XDG_RUNTIME_DIR, and an empty
    // name falls back to WAYLAND_DISPLAY / "wayland-0". Returns {} when a
    // relative name cannot be resolved.
    static std::string resolve_socket_path(std::string_view name);

    virtual bool screencap(/*out*/ cv::Mat& image) override;

private:
    bool init() override;
    bool prepare_buffer();    // Drops the capture source and buffer so the next capture rediscovers the
    // output layout; used after failures, as the source may be unusable.
    void reset();

    enum class CaptureResult
    {
        pending,
        complete,
        retry,
        failed,
    };

    std::shared_ptr<WaylandClient> client_;
    std::shared_ptr<weston_capture_v1> manager_;
    std::shared_ptr<wl_shm> shm_;
    std::shared_ptr<wl_output> output_;

    std::unique_ptr<weston_capture_source_v1> source_;
    // Must outlive the proxy: libwayland stores the pointer, not a copy, so
    // events dispatched from later screencap() calls still resolve to it.
    weston_capture_source_v1_listener source_listener_ = { };
    std::unique_ptr<MemfdBuffer> buffer_;
    std::unique_ptr<wl_buffer> buffer_obj_;

    // Capture layout advertised by the source. Protocol v1 delivers a single
    // format event; v2 delivers a batch of format events terminated by
    // formats_done, in which case pending_formats_ is promoted on done.
    std::vector<uint32_t> capture_formats_;
    std::vector<uint32_t> pending_formats_;
    bool formats_done_ = false;
    int capture_width_ = 0;
    int capture_height_ = 0;

    // Format and layout of the currently allocated buffer
    uint32_t buffer_format_ = 0;
    int buffer_width_ = 0;
    int buffer_height_ = 0;
    int buffer_stride_ = 0;
    int buffer_cv_type_ = 0;

    CaptureResult result_ = CaptureResult::pending;
};

MAA_CTRL_UNIT_NS_END
