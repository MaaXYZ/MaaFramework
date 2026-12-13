#pragma once

#include <cmath>
#include <random>

#include "MaaUtils/Logger.h"
#include "Resource/PipelineTypes.h"

MAA_TASK_NS_BEGIN

inline cv::Point rect_to_point(const cv::Rect& r, MAA_RES_NS::Action::PointMethod method, std::mt19937& engine)
{
    using enum MAA_RES_NS::Action::PointMethod;
    // 无截图时矩形可能超出 int 坐标范围，先用宽整数相加，再由 OpenCV 饱和转换。
    const cv::Point2l origin { r.x, r.y };
    const cv::Point center = origin + cv::Point2l { r.width / 2, r.height / 2 };
    const cv::Point last = origin + cv::Point2l { r.width - 1, r.height - 1 };

    switch (method) {
    case Center:
        return center;
    case Uniform:
    case UniformInset: {
        const int inset_x = method == UniformInset ? (last.x - r.x + 1) / 4 : 0;
        const int inset_y = method == UniformInset ? (last.y - r.y + 1) / 4 : 0;
        std::uniform_int_distribution<int> dist_x(r.x + inset_x, last.x - inset_x);
        std::uniform_int_distribution<int> dist_y(r.y + inset_y, last.y - inset_y);
        return { dist_x(engine), dist_y(engine) };
    }
    case Gaussian:
        break;
    }

    if (r.width <= 2 || r.height <= 2) {
        return center;
    }

    constexpr double kStdDevFactor = 3.0;
    std::normal_distribution<double> dist_x(r.x + r.width / 2.0, r.width / kStdDevFactor);
    std::normal_distribution<double> dist_y(r.y + r.height / 2.0, r.height / kStdDevFactor);

    constexpr int kMaxAttempts = 8;
    for (int i = 0; i < kMaxAttempts; ++i) {
        const double x = std::round(dist_x(engine));
        const double y = std::round(dist_y(engine));
        if (x >= r.x && x <= last.x && y >= r.y && y <= last.y) {
            return { static_cast<int>(x), static_cast<int>(y) };
        }
    }

    LogWarn << "Too many sampling attempts";
    return center;
}

MAA_TASK_NS_END
