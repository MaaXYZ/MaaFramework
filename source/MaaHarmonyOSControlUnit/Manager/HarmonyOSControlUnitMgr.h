#pragma once

#include <filesystem>

#include "General/HdcActivity.h"
#include "General/HdcConnection.h"
#include "General/HdcDeviceInfo.h"
#include "Input/HdcShellInput.h"
#include "MaaControlUnit/ControlUnitAPI.h"
#include "Screencap/HdcScreencap.h"

MAA_CTRL_UNIT_NS_BEGIN

class HarmonyOSControlUnitMgr : public HarmonyOSControlUnitAPI
{
public:
    HarmonyOSControlUnitMgr(
        std::filesystem::path hdc_path,
        std::string hdc_serial,
        MaaHarmonyOSScreencapMethod screencap_methods,
        MaaHarmonyOSInputMethod input_methods,
        json::object config,
        std::filesystem::path agent_path);

    ~HarmonyOSControlUnitMgr() override = default;

    bool connect() override;
    bool connected() const override;

    bool request_uuid(std::string& uuid) override;
    MaaControllerFeature get_features() const override;

    bool start_app(const std::string& intent) override;
    bool stop_app(const std::string& intent) override;

    bool screencap(cv::Mat& image) override;

    bool click(int x, int y) override;
    bool swipe(int x1, int y1, int x2, int y2, int duration) override;

    bool touch_down(int contact, int x, int y, int pressure) override;
    bool touch_move(int contact, int x, int y, int pressure) override;
    bool touch_up(int contact) override;

    bool click_key(int key) override;
    bool input_text(const std::string& text) override;

    bool key_down(int key) override;
    bool key_up(int key) override;

    bool inactive() override;

    json::object get_info() const override;

    bool find_device(std::vector<std::string>& devices) override;
    bool find_device(std::vector<std::string>& devices, std::chrono::milliseconds timeout) override;
    bool query_device_model(const std::string& serial, std::string& model, std::chrono::milliseconds timeout) override;
    bool try_connect_target(const std::string& serial, std::chrono::milliseconds timeout) override;
    bool shell(const std::string& cmd, std::string& output, std::chrono::milliseconds timeout) override;

private:
    const std::filesystem::path hdc_path_;
    const std::string hdc_serial_;
    const MaaHarmonyOSScreencapMethod screencap_methods_;
    const MaaHarmonyOSInputMethod input_methods_;
    const json::value config_;
    const std::filesystem::path agent_path_;

    HdcConnection connection_;
    HdcDeviceInfo device_info_;
    HdcActivity activity_;
    HdcScreencap screencap_;
    HdcShellInput input_;
};

MAA_CTRL_UNIT_NS_END
