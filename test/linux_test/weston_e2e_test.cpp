#include <cstring>
#include <iostream>
#include <memory>
#include <string>

#include <opencv2/imgcodecs.hpp>

#include "Screencap/WestonScreencap.h"
#include "Wayland/WaylandClient.h"

// Manual end-to-end driver for the Weston capture unit against a live Weston
// compositor. Drives the production WestonScreencap through the shared
// WaylandClient, so it exercises the exact code the controller framework runs.
//
//   weston_e2e_test <socket> shot <out.png>
//
// Not registered with CTest: it needs a live Weston compositor, and the
// privileged weston_capture_v1 protocol requires the compositor to grant
// this client capture permission.
namespace
{

int usage(const char* prog)
{
    std::cerr << "usage: " << prog << " <wayland-socket> shot <out.png>" << std::endl;
    return 1;
}

int fail(const char* what)
{
    std::cerr << "FAILED: " << what << std::endl;
    return 1;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 4) {
        return usage(argv[0]);
    }
    const std::string socket = argv[1];
    const std::string cmd = argv[2];
    const std::string out = argv[3];
    if (cmd != "shot") {
        return usage(argv[0]);
    }

    auto client = std::make_shared<MaaNS::CtrlUnitNs::WaylandClient>();
    if (!client->connect(socket, MaaNS::CtrlUnitNs::WlProtocolRequirement_WestonCapture)) {
        return fail("wayland connect");
    }

    MaaNS::CtrlUnitNs::WestonScreencap capture(client);
    for (int i = 0; i < 3; ++i) {
        cv::Mat image;
        // screencap() lazily initializes the capture source on first use.
        if (!capture.screencap(image)) {
            return fail("weston screencap");
        }
        std::cerr << "frame " << i << ": " << image.cols << "x" << image.rows << " type=" << image.type() << std::endl;
        if (i == 0 && !cv::imwrite(out, image)) {
            return fail("write png");
        }
    }
    std::cerr << "saved " << out << std::endl;
    return 0;
}
