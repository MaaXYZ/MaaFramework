#include "HdcActivity.h"

#include <meojson/json.hpp>

#include "Base/HdcOutput.h"
#include "MaaUtils/Logger.h"

using namespace std::chrono_literals;

MAA_CTRL_UNIT_NS_BEGIN

namespace
{

constexpr auto kCommandTimeout = 20s;

struct AppIntent
{
    std::string bundle;
    std::optional<std::string> ability;
};

std::optional<AppIntent> parse_intent(const std::string& intent)
{
    if (intent.empty() || intent.find('\0') != std::string::npos) {
        return std::nullopt;
    }

    const size_t slash = intent.find('/');
    AppIntent result { intent.substr(0, slash), std::nullopt };
    if (result.bundle.empty()) {
        return std::nullopt;
    }
    if (slash == std::string::npos) {
        return result;
    }

    if (intent.find('/', slash + 1) != std::string::npos) {
        return std::nullopt;
    }
    result.ability = intent.substr(slash + 1);
    if (result.ability->empty()) {
        return std::nullopt;
    }
    return result;
}

std::optional<std::string> find_main_ability(const json::value& value)
{
    if (value.is_object()) {
        auto ability = value.find<std::string>("mainAbility");
        if (ability && !ability->empty() && ability->find('\0') == std::string::npos) {
            return ability;
        }
        for (const auto& entry : value.as_object()) {
            ability = find_main_ability(entry.second);
            if (ability) {
                return ability;
            }
        }
    }
    else if (value.is_array()) {
        for (const auto& child : value.as_array()) {
            auto ability = find_main_ability(child);
            if (ability) {
                return ability;
            }
        }
    }
    return std::nullopt;
}

} // namespace

HdcActivity::HdcActivity(const HdcConnection& connection)
    : connection_(connection)
{
}

std::optional<std::string> HdcActivity::parse_main_ability(std::string_view output)
{
    const size_t json_begin = output.find('{');
    if (json_begin == std::string_view::npos) {
        return std::nullopt;
    }

    auto parsed = json::parse(output.substr(json_begin));
    if (!parsed) {
        return std::nullopt;
    }
    return find_main_ability(*parsed);
}

bool HdcActivity::start_with_ability(const std::string& bundle, const std::string& ability, bool cache_result)
{
    const std::string command = "aa start -a " + hdc_output::shell_quote(ability) + " -b " + hdc_output::shell_quote(bundle);
    std::string output;
    if (!connection_.run_shell(command, kCommandTimeout, output)) {
        LogError << "failed to execute aa start" << VAR(bundle) << VAR(ability) << VAR(output.size());
        return false;
    }
    if (!hdc_output::aa_start_ok(output)) {
        LogError << "aa start failed" << VAR(bundle) << VAR(ability) << VAR(output);
        return false;
    }

    if (cache_result) {
        std::lock_guard lock(mutex_);
        ability_cache_.insert_or_assign(bundle, ability);
    }
    LogInfo << "HarmonyOS application started" << VAR(bundle) << VAR(ability);
    return true;
}

bool HdcActivity::start_app(const std::string& intent)
{
    LogFunc << VAR(intent);

    if (!connection_.connected()) {
        LogError << "cannot start a HarmonyOS application while disconnected" << VAR(intent);
        return false;
    }

    auto parsed_intent = parse_intent(intent);
    if (!parsed_intent) {
        LogError << "invalid HarmonyOS application intent" << VAR(intent);
        return false;
    }
    if (parsed_intent->ability) {
        return start_with_ability(parsed_intent->bundle, *parsed_intent->ability, false);
    }

    const std::string& bundle = parsed_intent->bundle;
    std::optional<std::string> cached_ability;
    {
        std::lock_guard lock(mutex_);
        const auto cached = ability_cache_.find(bundle);
        if (cached != ability_cache_.end()) {
            cached_ability = cached->second;
        }
    }
    if (cached_ability) {
        if (start_with_ability(bundle, *cached_ability, false)) {
            return true;
        }
        std::lock_guard lock(mutex_);
        ability_cache_.erase(bundle);
        LogWarn << "cached HarmonyOS ability failed; resolving it again" << VAR(bundle) << VAR(*cached_ability);
    }

    const std::string dump_command = "bm dump -n " + hdc_output::shell_quote(bundle);
    std::string dump_output;
    const bool dump_ran = connection_.run_shell(dump_command, kCommandTimeout, dump_output);
    if (dump_ran) {
        auto ability = parse_main_ability(dump_output);
        if (ability) {
            return start_with_ability(bundle, *ability, true);
        }
    }
    const bool dump_failed = !parse_main_ability(dump_output) && hdc_output::has_failure_marker(dump_output);
    LogWarn << "failed to resolve mainAbility; trying conventional names" << VAR(bundle) << VAR(dump_ran) << VAR(dump_failed)
            << VAR(dump_output.size());

    if (start_with_ability(bundle, bundle + ".MainAbility", true)) {
        return true;
    }
    return start_with_ability(bundle, bundle + ".EntryAbility", true);
}

bool HdcActivity::stop_app(const std::string& intent)
{
    LogFunc << VAR(intent);

    if (!connection_.connected()) {
        LogError << "cannot stop a HarmonyOS application while disconnected" << VAR(intent);
        return false;
    }

    auto parsed_intent = parse_intent(intent);
    if (!parsed_intent) {
        LogError << "invalid HarmonyOS application intent" << VAR(intent);
        return false;
    }

    const std::string command = "aa force-stop " + hdc_output::shell_quote(parsed_intent->bundle);
    std::string output;
    if (!connection_.run_shell(command, kCommandTimeout, output)) {
        LogError << "failed to execute aa force-stop" << VAR(parsed_intent->bundle) << VAR(output.size());
        return false;
    }
    if (!hdc_output::aa_stop_ok(output)) {
        LogError << "aa force-stop failed" << VAR(parsed_intent->bundle) << VAR(output);
        return false;
    }
    return true;
}

void HdcActivity::reset()
{
    std::lock_guard lock(mutex_);
    ability_cache_.clear();
}

MAA_CTRL_UNIT_NS_END
