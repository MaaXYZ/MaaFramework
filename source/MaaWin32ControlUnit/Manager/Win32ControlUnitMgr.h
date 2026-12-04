#pragma once

#include <atomic>
#include <filesystem>
#include <ostream>
#include <unordered_map>
#include <unordered_set>

#include "Base/UnitBase.h"
#include "Input/BackgroundManagedKeyInput.h"
#include "MaaControlUnit/ControlUnitAPI.h"
#include "MaaFramework/MaaDef.h"
#include "MaaUtils/SafeWindows.hpp"

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

class Win32ControlUnitMgr
    : public Win32ControlUnitAPI
    , public BindableUnit
{
public:
    Win32ControlUnitMgr(
        HWND hWnd,
        MaaWin32ScreencapMethod screencap_method,
        MaaWin32InputMethod mouse_method,
        MaaWin32InputMethod keyboard_method);
    virtual ~Win32ControlUnitMgr() override = default;

public: // from ControlUnitAPI
    virtual bool connect() override;
    virtual bool connected() const override;
    bool bind_target(const BindTargetParam& target, const std::atomic_bool& stop) override;

    virtual bool request_uuid(/*out*/ std::string& uuid) override;
    virtual MaaControllerFeature get_features() const override;

    virtual bool start_app(const std::string& intent) override;
    virtual bool stop_app(const std::string& intent) override;

    virtual bool screencap(/*out*/ cv::Mat& image) override;

    virtual bool click(int x, int y) override;
    virtual bool swipe(int x1, int y1, int x2, int y2, int duration) override;

    virtual bool touch_down(int contact, int x, int y, int pressure) override;
    virtual bool touch_move(int contact, int x, int y, int pressure) override;
    virtual bool touch_up(int contact) override;

    virtual bool relative_move(int dx, int dy) override;

    virtual bool click_key(int key) override;
    virtual bool input_text(const std::string& text) override;

    virtual bool key_down(int key) override;
    virtual bool key_up(int key) override;

    virtual bool scroll(int dx, int dy) override;

    virtual bool set_mouse_lock_follow(bool enabled) override;
    virtual bool set_background_managed_keys_option(const int32_t* keycodes, size_t count) override;

    virtual bool inactive() override;

    virtual json::object get_info() const override;

private:
    enum class ScreencapMethod
    {
        UnknownYet,
        GDI,
        FramePool,
        DXGI_DesktopDup,
        DXGI_DesktopDup_Window,
        PrintWindow,
        ScreenDC,
    };

    bool set_target(HWND hwnd, MaaWin32ScreencapMethod methods);
    std::unordered_map<ScreencapMethod, std::shared_ptr<ScreencapBase>> build_screencap_units() const;
    bool init_screencap();
    std::shared_ptr<InputBase> make_input(MaaWin32InputMethod method) const;

    std::shared_ptr<ScreencapBase> speed_test(const std::unordered_map<ScreencapMethod, std::shared_ptr<ScreencapBase>>& units) const;

private:
    const HWND initial_hwnd_;
    std::atomic<HWND> hwnd_ = nullptr;
    MaaWin32ScreencapMethod screencap_method_ = MaaWin32ScreencapMethod_None;
    MaaWin32ScreencapMethod capture_methods_ = MaaWin32ScreencapMethod_None;
    MaaWin32InputMethod mouse_method_ = MaaWin32InputMethod_None;
    MaaWin32InputMethod keyboard_method_ = MaaWin32InputMethod_None;

    std::atomic_bool connected_ = false;
    std::shared_ptr<InputBase> mouse_ = nullptr;
    std::shared_ptr<InputBase> keyboard_ = nullptr;
    std::shared_ptr<ScreencapBase> screencap_ = nullptr;

    std::shared_ptr<BackgroundManagedKeyInput> background_keyboard_ = nullptr;
    std::unordered_set<int> managed_keys_;
};

MAA_CTRL_UNIT_NS_END
