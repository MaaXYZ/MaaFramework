#pragma once

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>

#include <meojson/json.hpp>

namespace mumu_adb
{
struct MumuInfo
{
    std::string index;
    std::string name;
    std::string adb_host_ip;
    int adb_port = 0;

    MEO_JSONIZATION(index, name, MEO_OPT adb_host_ip, MEO_OPT adb_port);
};

struct MumuAdbInfo
{
    std::string adb_host;
    int adb_port = 0;

    MEO_JSONIZATION(adb_host, adb_port);
};

inline bool is_indexed_response(const json::value& adb)
{
    if (!adb.is_object()) {
        return false;
    }
    return adb.as_object().empty() || std::ranges::any_of(adb.as_object(), [](const auto& entry) {
               const auto& index = entry.first;
               return !index.empty() && std::ranges::all_of(index, [](unsigned char c) { return std::isdigit(c); });
           });
}

inline bool is_single_raw_instance(const json::value& info)
{
    // Count the original entries, not just the entries we successfully parsed.
    return (info.is<MumuInfo>() && !is_indexed_response(info)) || (info.is_object() && info.as_object().size() == 1);
}

inline std::optional<MumuAdbInfo> resolve_endpoint(const MumuInfo& info, const json::value& adb, bool raw_single, bool indexed)
{
    MumuAdbInfo endpoint {};
    if (indexed) {
        // An indexed response is authoritative, including missing or invalid
        // indices. Falling back here can resurrect a stopped VM.
        if (!adb.contains(info.index) || !adb.at(info.index).is<MumuAdbInfo>()) {
            return std::nullopt;
        }
        endpoint = adb.at(info.index).as<MumuAdbInfo>();
    }
    else if (raw_single && adb.is<MumuAdbInfo>()) {
        endpoint = adb.as<MumuAdbInfo>();
    }
    else {
        // Older managers can fail, return an unrecognized response or provide
        // a flat response that cannot safely be associated with an instance.
        endpoint = { info.adb_host_ip, info.adb_port };
    }
    if (endpoint.adb_host.empty() || endpoint.adb_port <= 0 || endpoint.adb_port > 65535) {
        return std::nullopt;
    }
    return endpoint;
}
} // namespace mumu_adb
