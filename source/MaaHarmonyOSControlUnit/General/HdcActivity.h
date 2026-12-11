#pragma once

#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "Common/Conf.h"
#include "General/HdcConnection.h"

MAA_CTRL_UNIT_NS_BEGIN

class HdcActivity
{
public:
    explicit HdcActivity(const HdcConnection& connection);

    bool start_app(const std::string& intent);
    bool stop_app(const std::string& intent);
    void reset();

    static std::optional<std::string> parse_main_ability(std::string_view output);

private:
    bool start_with_ability(const std::string& bundle, const std::string& ability, bool cache_result);

private:
    const HdcConnection& connection_;

    std::mutex mutex_;
    std::unordered_map<std::string, std::string> ability_cache_;
};

MAA_CTRL_UNIT_NS_END
