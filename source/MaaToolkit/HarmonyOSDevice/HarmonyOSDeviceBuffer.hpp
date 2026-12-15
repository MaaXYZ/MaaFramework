#pragma once

#include <ostream>

#include <meojson/json.hpp>

#include "API/MaaToolkitBufferTypes.hpp"
#include "Common/Conf.h"
#include "MaaUtils/Buffer/ListBuffer.hpp"
#include "MaaUtils/JsonExt.hpp"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

MAA_TOOLKIT_NS_BEGIN

struct HarmonyOSDevice
{
    std::string name;
    std::filesystem::path hdc_path;
    std::string hdc_serial;
    MaaHarmonyOSScreencapMethod screencap_methods = MaaHarmonyOSScreencapMethod_Default;
    MaaHarmonyOSInputMethod input_methods = MaaHarmonyOSInputMethod_Default;
    json::object config;

    MEO_TOJSON(name, hdc_path, hdc_serial, screencap_methods, input_methods, config);
};

class HarmonyOSDeviceBuffer : public MaaToolkitHarmonyOSDevice
{
public:
    HarmonyOSDeviceBuffer(const HarmonyOSDevice& device)
        : name_(device.name)
        , hdc_path_(path_to_utf8_string(device.hdc_path))
        , hdc_serial_(device.hdc_serial)
        , screencap_methods_(device.screencap_methods)
        , input_methods_(device.input_methods)
        , config_(device.config.to_string())
    {
    }

    virtual ~HarmonyOSDeviceBuffer() override = default;

    virtual const std::string& name() const override { return name_; }

    virtual const std::string& hdc_path() const override { return hdc_path_; }

    virtual const std::string& hdc_serial() const override { return hdc_serial_; }

    virtual MaaHarmonyOSScreencapMethod screencap_methods() const override { return screencap_methods_; }

    virtual MaaHarmonyOSInputMethod input_methods() const override { return input_methods_; }

    virtual const std::string& config() const override { return config_; }

private:
    std::string name_;
    std::string hdc_path_;
    std::string hdc_serial_;
    MaaHarmonyOSScreencapMethod screencap_methods_ = MaaHarmonyOSScreencapMethod_Default;
    MaaHarmonyOSInputMethod input_methods_ = MaaHarmonyOSInputMethod_Default;
    std::string config_;
};

MAA_TOOLKIT_NS_END

struct MaaToolkitHarmonyOSDeviceList : public MAA_NS::ListBuffer<MAA_TOOLKIT_NS::HarmonyOSDeviceBuffer>
{
    virtual ~MaaToolkitHarmonyOSDeviceList() override = default;
};
