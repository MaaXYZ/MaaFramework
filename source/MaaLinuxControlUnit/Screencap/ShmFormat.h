#pragma once

#include <optional>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

// Shared mapping of wl_shm formats to OpenCV element types and colour
// conversion, used by every shm-based screencap backend (Wlr, ExtImage,
// Weston). wl_shm enum values are DRM fourccs, so capture sources that
// advertise DRM formats (weston_capture_source_v1) can use the same table.
struct ShmFormatInfo
{
    int cv_type;
    // cvtColor code, or nullopt when the buffer already holds BGR and only
    // needs a plain copy.
    std::optional<int> cvt_mode;

    int bpp() const { return static_cast<int>(CV_ELEM_SIZE(cv_type)); }
};

inline std::optional<ShmFormatInfo> lookup_shm_format(uint32_t format)
{
    switch (format) {
    case WL_SHM_FORMAT_XBGR8888:
    case WL_SHM_FORMAT_ABGR8888:
        return ShmFormatInfo { .cv_type = CV_8UC4, .cvt_mode = cv::COLOR_RGBA2BGR };
    case WL_SHM_FORMAT_ARGB8888:
    case WL_SHM_FORMAT_XRGB8888:
        return ShmFormatInfo { .cv_type = CV_8UC4, .cvt_mode = cv::COLOR_BGRA2BGR };
    case WL_SHM_FORMAT_RGB888:
        return ShmFormatInfo { .cv_type = CV_8UC3, .cvt_mode = std::nullopt };
    case WL_SHM_FORMAT_BGR888:
        return ShmFormatInfo { .cv_type = CV_8UC3, .cvt_mode = cv::COLOR_RGB2BGR };
    case WL_SHM_FORMAT_RGB565:
        return ShmFormatInfo { .cv_type = CV_8UC2, .cvt_mode = cv::COLOR_BGR5652BGR };
    default:
        return std::nullopt;
    }
}

// Converts a captured shm buffer into a BGR image via the shared format
// table. Returns false on unsupported formats.
inline bool convert_shm_buffer(const cv::Mat& raw, uint32_t format, /*out*/ cv::Mat& image)
{
    const auto info = lookup_shm_format(format);
    if (!info.has_value()) {
        LogError << "Unsupported wl_shm_format" << VAR(format);
        return false;
    }

    if (info->cvt_mode.has_value()) {
        cv::cvtColor(raw, image, info->cvt_mode.value());
    }
    else {
        raw.copyTo(image);
    }
    return true;
}

constexpr uint32_t drm_fourcc(char a, char b, char c, char d)
{
    return uint32_t(a) | (uint32_t(b) << 8) | (uint32_t(c) << 16) | (uint32_t(d) << 24);
}

// wl_shm predates the DRM fourcc convention: its ARGB8888 / XRGB8888 enum
// values are 0 / 1 instead of the fourccs, while every other format keeps the
// DRM value. Sources that advertise DRM formats (weston_capture_source_v1)
// therefore only need these two translated to obtain the matching wl_shm
// enum for buffer creation and support checks.
inline uint32_t drm_to_shm_format(uint32_t drm_format)
{
    switch (drm_format) {
    case drm_fourcc('A', 'R', '2', '4'):
        return WL_SHM_FORMAT_ARGB8888;
    case drm_fourcc('X', 'R', '2', '4'):
        return WL_SHM_FORMAT_XRGB8888;
    default:
        return drm_format;
    }
}

MAA_CTRL_UNIT_NS_END
