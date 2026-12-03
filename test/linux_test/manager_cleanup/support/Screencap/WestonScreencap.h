#pragma once
#include "Backends.h"

MAA_CTRL_UNIT_NS_BEGIN

class WestonScreencap : public TestScreencap
{
public:
    explicit WestonScreencap(std::shared_ptr<WaylandClient> client)
        : TestScreencap(std::move(client))
    {
    }

    static std::string resolve_socket_path(const std::string& path) { return path; }

    bool init() override
    {
        ++ManagerCleanupTest::state.weston_screencap_inits;
        return TestScreencap::init();
    }
};

MAA_CTRL_UNIT_NS_END
