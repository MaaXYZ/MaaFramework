#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <utility>

#include "MaaControlUnit/ControlUnitAPI.h"
#include "MaaFramework/MaaDef.h"

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

class PlayToolsClient;

class PlayCoverControlUnitMgr : public ControlUnitAPI
{
public:
    PlayCoverControlUnitMgr(std::string address, std::string uuid);
    virtual ~PlayCoverControlUnitMgr() override;

public:
    virtual bool connect() override;
    virtual bool connected() const override;

    virtual bool request_uuid(std::string& uuid) override;
    virtual MaaControllerFeature get_features() const override;

    virtual bool start_app(const std::string& intent) override;
    virtual bool stop_app(const std::string& intent) override;

    virtual bool screencap(cv::Mat& image) override;

    virtual bool click(int x, int y) override;
    virtual bool swipe(int x1, int y1, int x2, int y2, int duration) override;

    virtual bool touch_down(int contact, int x, int y, int pressure) override;
    virtual bool touch_move(int contact, int x, int y, int pressure) override;
    virtual bool touch_up(int contact) override;

    virtual bool click_key(int key) override;
    virtual bool input_text(const std::string& text) override;

    virtual bool key_down(int key) override;
    virtual bool key_up(int key) override;

    virtual bool inactive() override;

    virtual json::object get_info() const override;

private:
    std::unique_ptr<PlayToolsClient> client_;
    struct WindowStream;
    bool capture_window(cv::Mat& image);
    std::shared_ptr<WindowStream> stream_;
    bool warned_permission_ = false;
    std::string address_;
    std::string uuid_;
    std::unordered_map<int, std::pair<int, int>> last_touch_points_;
};

MAA_CTRL_UNIT_NS_END
