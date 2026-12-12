#pragma once

#include <map>

#include "BrowserConfig.h"
#include "CDP/Client.h"
#include "MaaControlUnit/ControlUnitAPI.h"

MAA_CTRL_UNIT_NS_BEGIN

class BrowserProcess;

class BrowserControlUnitMgr final : public BrowserControlUnitAPI
{
public:
    BrowserControlUnitMgr(std::string target_id, MaaBrowserInputMethod input_method, BrowserConfig config);
    ~BrowserControlUnitMgr() override;

    bool find_pages(json::array& pages) override;
    bool set_target(const std::string& target_id) override;

    bool connect() override;
    bool connected() const override;
    bool request_uuid(std::string& uuid) override;
    MaaControllerFeature get_features() const override;
    json::object get_info() const override;
    bool inactive() override;

    bool screencap(cv::Mat& image) override;
    bool touch_down(int contact, int x, int y, int pressure) override;
    bool touch_move(int contact, int x, int y, int pressure) override;
    bool touch_up(int contact) override;
    bool scroll(int dx, int dy) override;
    bool key_down(int key) override;
    bool key_up(int key) override;
    bool input_text(const std::string& text) override;

    bool start_app(const std::string&) override { return false; }
    bool stop_app(const std::string&) override { return false; }
    bool click(int, int) override { return false; }
    bool swipe(int, int, int, int, int) override { return false; }
    bool click_key(int) override { return false; }

private:
    bool open();
    bool list_pages(json::array& pages);
    void disconnect();
    bool dispatch(const std::string& method, json::object params);
    bool mouse_event(const std::string& type, int contact, cv::Point2d point);
    bool touch_event(const std::string& type, int contact, cv::Point2d point);
    bool key_event(int key, bool down);

    const MaaBrowserInputMethod input_method_;
    const BrowserConfig config_;
    std::unique_ptr<BrowserProcess> process_;
    mutable std::mutex mutex_;
    std::string target_id_;
    std::unique_ptr<CdpClient> client_;
    // Status queries must not wait for Chrome's approval dialog or an in-flight screenshot.
    mutable std::mutex state_mutex_;
    std::string session_;
    double scale_ = 1;
    cv::Point2d cursor_;
    int buttons_ = 0;
    int modifiers_ = 0;
    std::map<int, cv::Point2d> touches_;
};

MAA_CTRL_UNIT_NS_END
