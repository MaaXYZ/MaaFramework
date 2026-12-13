#include "PointSampling.h"

#include <iostream>
#include <random>
#include <vector>

#include "Task/Component/PointSampling.hpp"

namespace
{
using MAA_RES_NS::Action::PointMethod;
using MAA_TASK_NS::rect_to_point;

const cv::Rect target { 13, 27, 4, 4 };

bool test_uniform(PointMethod method, const cv::Rect& expected)
{
    std::mt19937 engine(1638);
    std::vector<int> counts(expected.area());
    constexpr int kSamples = 4096;
    for (int i = 0; i < kSamples; ++i) {
        const auto point = rect_to_point(target, method, engine);
        if (!expected.contains(point)) {
            std::cerr << "Point outside expected sampling rectangle\n";
            return false;
        }
        ++counts[(point.y - expected.y) * expected.width + point.x - expected.x];
    }

    // 允许标准库采用不同的均匀分布实现，同时能发现遗漏像素或明显偏向中心。
    const int mean_count = kSamples / expected.area();
    for (int count : counts) {
        if (count < mean_count / 2 || count > mean_count + mean_count / 2) {
            std::cerr << "Unexpected pixel frequency in uniform sampling: " << count << '\n';
            return false;
        }
    }
    return true;
}
} // namespace

bool test_point_sampling()
{
    using enum PointMethod;
    if (!test_uniform(Uniform, target) || !test_uniform(UniformInset, { 14, 28, 2, 2 })) {
        return false;
    }

    std::mt19937 engine(1638);
    bool sampled_off_center = false;
    for (int i = 0; i < 64; ++i) {
        const auto point = rect_to_point(target, Gaussian, engine);
        if (!target.contains(point)) {
            std::cerr << "Gaussian point outside target rectangle\n";
            return false;
        }
        sampled_off_center |= point != cv::Point { 15, 29 };
    }
    if (!sampled_off_center) {
        std::cerr << "Gaussian sampling always returned the center\n";
    }
    return sampled_off_center;
}
