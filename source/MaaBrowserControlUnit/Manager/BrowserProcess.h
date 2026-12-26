#pragma once

#include <memory>

#include "MaaUtils/IOStream/BoostIO.hpp"

#include "BrowserConfig.h"
#include "CDP/Client.h"

MAA_CTRL_UNIT_NS_BEGIN

class BrowserProcess
{
public:
    ~BrowserProcess();

    bool connect(const BrowserConfig& config, std::unique_ptr<CdpClient>& client, std::string& target_id);
    void close_if_idle();

private:
    bool running();
    bool start(const BrowserConfig& config);
    bool open(CdpClient& client, int timeout = 5);
    bool create_page(const BrowserConfig& config, CdpClient& client, std::string& target_id, bool close_startup_blank);
    void stop();

    boost::process::child child_;
    CdpEndpoint endpoint_;
    bool closing_ = false;
};

MAA_CTRL_UNIT_NS_END
