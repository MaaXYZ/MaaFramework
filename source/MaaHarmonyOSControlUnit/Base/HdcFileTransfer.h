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
    // Allocates (or re-registers) a deterministic device-side slot that stays
    // registered until mark_clean() or remove() confirms the device-side delete.
    std::optional<HdcTempFile> make_slot_file(uint64_t instance_id, std::string_view tag, std::string_view extension);
    bool recv(const HdcTempFile& file, std::vector<uint8_t>& content);
    // Receives the file but keeps the device-side slot (and its registration) for
    // reuse; only the host-side copy is deleted on success.
    bool recv_keep_device(const HdcTempFile& file, std::vector<uint8_t>& content);
    // Drops the registration after the device-side file is known to be gone (for
    // example the inline command's `; rm -f` suffix succeeded). No hdc call.
    void mark_clean(const HdcTempFile& file);
    void remove(const HdcTempFile& file);
    void cleanup();

private:
    const HdcConnection& connection_;

    std::mutex mutex_;
    std::map<std::string, std::filesystem::path> temp_files_;
};

MAA_CTRL_UNIT_NS_END
