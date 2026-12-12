#include "Manager/BrowserControlUnitMgr.h"

#include <cmath>

#include <ixwebsocket/IXBase64.h>
#include <opencv2/imgcodecs.hpp>

#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

bool BrowserControlUnitMgr::screencap(cv::Mat& image)
{
    std::scoped_lock lock(mutex_);
    if (session_.empty()) {
        return false;
    }
    // The PNG includes scrollbars, but Page.getLayoutMetrics excludes them.
    auto metrics = client_->call(
        "Runtime.evaluate",
        { { "expression", "({ratio: window.devicePixelRatio * window.visualViewport.scale, hidden: document.hidden})" },
          { "throwOnSideEffect", true },
          { "returnByValue", true } },
        session_);
    double ratio = metrics ? metrics->get("result", "value", "ratio", 0.0) : 0;
    if (!std::isfinite(ratio) || ratio <= 0) {
        return false;
    }

    // Chrome can suspend compositing in background tabs. Request a tiny screencast
    // just for the duration of the full-resolution capture, without activating the tab.
    bool hidden = metrics->get("result", "value", "hidden", false);
    if (hidden && !dispatch("Page.startScreencast", { { "maxWidth", 2 }, { "maxHeight", 2 }, { "everyNthFrame", 1000 } })) {
        return false;
    }
    auto result = client_->call(
        "Page.captureScreenshot",
        { { "format", "png" }, { "fromSurface", true }, { "captureBeyondViewport", false } },
        session_);
    if (hidden && !dispatch("Page.stopScreencast", {})) {
        return false;
    }
    if (!result || !result->exists("data") || !(*result)["data"].is_string()) {
        return false;
    }

    const auto& data = (*result)["data"].as_string();
    std::string png;
    // IXBase64 indexes by char. Validate ASCII before passing it data from the socket.
    constexpr auto alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";
    if (!data.starts_with("iVBORw0KGgo") || data.find_first_not_of(alphabet) != std::string::npos
        || !macaron::Base64::Decode(data, png).empty()) {
        return false;
    }
    try {
        cv::Mat bytes(1, static_cast<int>(png.size()), CV_8UC1, png.data());
        image = cv::imdecode(bytes, cv::IMREAD_COLOR);
    }
    catch (const cv::Exception&) {
        LogError << "Invalid browser screenshot";
        return false;
    }
    if (image.empty()) {
        return false;
    }
    // ControllerAgent maps the Pipeline to raw pixels. CDP takes viewport CSS pixels.
    scale_ = 1.0 / ratio;
    return true;
}

MAA_CTRL_UNIT_NS_END
