#pragma once

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

class HdcProcess
{
public:
    explicit HdcProcess(std::filesystem::path hdc_path);

    std::filesystem::path executable() const;
    bool run(const std::vector<std::string>& argv, std::chrono::milliseconds timeout, std::string& output) const;

private:
    std::filesystem::path hdc_path_;
};

MAA_CTRL_UNIT_NS_END
