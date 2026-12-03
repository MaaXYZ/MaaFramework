#include "DefaultPipelineMgr.h"

#include "MaaUtils/Logger.h"
#include "PipelineParser.h"

MAA_RES_NS_BEGIN

namespace
{

void rename_alias(json::object& fields, const std::string& alias, const std::string& key)
{
    if (const auto* value = fields.find_value(alias)) {
        if (!fields.contains(key)) {
            fields[key] = *value;
        }
        fields.erase(alias);
    }
}

void normalize_aliases(Recognition::Type type, json::object& fields)
{
    rename_alias(fields, "order", "order_by");
    if (type == Recognition::Type::OCR) {
        rename_alias(fields, "text", "expected");
    }
}

void normalize_aliases(Action::Type type, json::object& fields)
{
    if (type == Action::Type::KeyDown || type == Action::Type::KeyUp) {
        rename_alias(fields, "key_code", "key");
    }
}

template <typename Type>
bool parse_type_defaults(
    const json::object& input,
    const std::string& key,
    const std::unordered_map<std::string, Type>& types,
    auto& defaults,
    Type node_type,
    auto& node_param,
    auto parse)
{
    for (const auto& [name, section] : input) {
        auto type_it = types.find(name);
        if (type_it == types.end()) {
            continue;
        }
        auto type = type_it->second;
        std::string declared_name;
        json::value fields;
        if (!section.is_object() || !PipelineParser::unpack_algorithm(section, key, declared_name, fields) || !fields.is_object()) {
            LogError << "Invalid default parameters" << VAR(name) << VAR(section);
            return false;
        }
        if (declared_name == "Default" && defaults.contains(type)) {
            declared_name = name;
        }
        auto declared = types.find(declared_name);
        if (declared == types.end() || declared->second != type) {
            LogError << "Mismatched default type" << VAR(name) << VAR(declared_name);
            return false;
        }

        // Keep only configured fields so later changes to lower-priority common defaults can still take effect.
        auto& patch = fields.as_object();
        normalize_aliases(type, patch);
        patch[key] = name;
        defaults[type].fields |= std::move(patch);
    }

    for (auto& [type, entry] : defaults) {
        Type parsed_type = Type::Invalid;
        if (!parse(entry.fields, parsed_type, entry.param, node_type, node_param, { }) || parsed_type != type) {
            LogError << "Failed to parse default parameters" << VAR(entry.fields);
            return false;
        }
    }
    if (auto it = defaults.find(node_type); it != defaults.end()) {
        node_param = it->second.param;
    }
    return true;
}

} // namespace

bool DefaultPipelineMgr::load(const std::filesystem::path& path)
{
    LogFunc << VAR(path);

    auto json_opt = json::open(path, true, true);
    if (!json_opt || !json_opt->is_object()) {
        LogError << "Failed to read default pipeline object" << VAR(path);
        return false;
    }
    const auto& json = json_opt->as_object();
    LogInfo << VAR(json);

    auto next = state_;
    if (auto defaults = json.find_value("Default");
        defaults && !PipelineParser::parse_node({ }, *defaults, next.common, state_.common, { })) {
        return false;
    }
    auto& pipeline = next.pipeline;
    pipeline = next.common;
    if (!parse_type_defaults(
            json,
            "recognition",
            Recognition::kTypeMap,
            next.recognitions,
            pipeline.reco_type,
            pipeline.reco_param,
            PipelineParser::parse_recognition)
        || !parse_type_defaults(
            json,
            "action",
            Action::kTypeMap,
            next.actions,
            pipeline.action_type,
            pipeline.action_param,
            PipelineParser::parse_action)) {
        return false;
    }

    state_ = std::move(next);
    return true;
}

void DefaultPipelineMgr::clear()
{
    LogFunc;

    state_ = { };
}

MAA_RES_NS_END
