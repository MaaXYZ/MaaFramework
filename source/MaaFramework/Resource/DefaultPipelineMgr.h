#pragma once

#include <filesystem>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include <meojson/json.hpp>

#include "Common/Conf.h"
#include "MaaUtils/NonCopyable.hpp"
#include "PipelineTypes.h"

MAA_RES_NS_BEGIN

class DefaultPipelineMgr : public NonCopyable
{
public:
    bool load(const std::filesystem::path& path);
    void clear();

public:
    const PipelineData& get_pipeline() const { return state_.pipeline; }

    template <typename T>
    struct is_shared_ptr : std::false_type
    {
    };

    template <typename T>
    struct is_shared_ptr<std::shared_ptr<T>> : std::true_type
    {
    };

    template <typename RecoParam>
    RecoParam get_recognition_param(Recognition::Type type) const
    {
        auto iter = state_.recognitions.find(type);
        if (iter == state_.recognitions.end()) {
            if constexpr (is_shared_ptr<RecoParam>::value) {
                return std::make_shared<typename RecoParam::element_type>();
            }
            else {
                return { };
            }
        }
        return std::get<RecoParam>(iter->second.param);
    }

    template <typename ActParam>
    ActParam get_action_param(Action::Type type) const
    {
        auto iter = state_.actions.find(type);
        if (iter == state_.actions.end()) {
            return { };
        }
        return std::get<ActParam>(iter->second.param);
    }

private:
    template <typename Param>
    struct TypeDefaults
    {
        json::object fields;
        Param param;
    };

    struct State
    {
        PipelineData common;   // Accumulated Default section.
        PipelineData pipeline; // New-node defaults after applying matching type sections.
        std::unordered_map<Recognition::Type, TypeDefaults<Recognition::Param>> recognitions;
        std::unordered_map<Action::Type, TypeDefaults<Action::Param>> actions;
    };

    State state_;
};

MAA_RES_NS_END
