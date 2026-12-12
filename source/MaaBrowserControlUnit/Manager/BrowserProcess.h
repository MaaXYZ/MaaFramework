#pragma once

#include "MaaUtils/IOStream/BoostIO.hpp"

#include "BrowserConfig.h"
#include "CDP/Client.h"

MAA_CTRL_UNIT_NS_BEGIN

class BrowserProcess
{
public:
    ~BrowserProcess();

    bool connect(const BrowserConfig& config, CdpClient& client, std::string& target_id);

private:
    bool running();
    bool start(const BrowserConfig& config);
    bool open(CdpClient& client);
    void stop();

    boost::process::child child_;
    CdpEndpoint endpoint_;
};

MAA_CTRL_UNIT_NS_END
