#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

class HdcConnection;

struct HdcTempFile
{
    std::string device_path;
    std::filesystem::path host_path;
};

class HdcFileTransfer
{
public:
    explicit HdcFileTransfer(const HdcConnection& connection);
    ~HdcFileTransfer();

    std::optional<HdcTempFile> make_temp_file(std::string_view extension);
    bool recv(const HdcTempFile& file, std::vector<uint8_t>& content);
    void remove(const HdcTempFile& file);
    void cleanup();

private:
    const HdcConnection& connection_;

    std::mutex mutex_;
    std::map<std::string, std::filesystem::path> temp_files_;
};

MAA_CTRL_UNIT_NS_END
