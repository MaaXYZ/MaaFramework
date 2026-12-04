#include <cstring>
#include <iostream>
#include <memory>
#include <string>

#include <opencv2/imgcodecs.hpp>

#include "Input/WlrInput.h"
#include "Screencap/ExtImageScreencap.h"
#include "Wayland/WaylandClient.h"

// Manual end-to-end driver for the Wayland control units against a live
// compositor (e.g. wlroots/sway >= 0.19). Unlike ext_image_screencap_bench,
// which links the protocol code directly, this drives the production
// ExtImageScreencap and WlrInput classes, so it exercises the exact code the
// controller framework runs, including the buffer transform inversion.
//
//   wayland_e2e_test <socket> shot <out.png>
//   wayland_e2e_test <socket> click <x> <y>        logical coordinates, as in a screenshot
//   wayland_e2e_test <socket> text <chars>
//   wayland_e2e_test <socket> key <linux-scancode>  press+release (e.g. 1 = KEY_ESC)
//
// Not registered with CTest: it needs a live compositor.

namespace
{

int usage(const char* prog)
{
    std::cerr << "usage: " << prog << " <wayland-socket> shot <out.png>\n"
              << "       " << prog << " <wayland-socket> click <x> <y>\n"
              << "       " << prog << " <wayland-socket> text <chars>\n"
              << "       " << prog << " <wayland-socket> key <linux-scancode>" << std::endl;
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
    if (argc < 4) {
        return usage(argv[0]);
    }
    const std::string socket = argv[1];
    const std::string cmd = argv[2];

    auto client = std::make_shared<MaaNS::CtrlUnitNs::WaylandClient>();
    const uint32_t requirements = MaaNS::CtrlUnitNs::WlProtocolRequirement_ExtImageCapture
                                  | MaaNS::CtrlUnitNs::WlProtocolRequirement_VirtualKeyboard
                                  | MaaNS::CtrlUnitNs::WlProtocolRequirement_VirtualPointer;
    if (!client->connect(socket, requirements)) {
        return fail("wayland connect");
    }

    if (cmd == "shot") {
        if (argc != 4) {
            return usage(argv[0]);
        }
        MaaNS::CtrlUnitNs::ExtImageScreencap screencap(client);
        cv::Mat image;
        if (!screencap.screencap(image)) {
            return fail("screencap");
        }
        if (!cv::imwrite(argv[3], image)) {
            return fail("imwrite");
        }
        std::cout << "OK shot " << image.cols << "x" << image.rows << " -> " << argv[3] << std::endl;
        return 0;
    }

    if (cmd == "click") {
        if (argc != 5) {
            return usage(argv[0]);
        }
        const int x = std::atoi(argv[3]);
        const int y = std::atoi(argv[4]);
        MaaNS::CtrlUnitNs::WlrInput input(client);
        if (!input.init() || !input.touch_down(0, x, y, 0) || !input.touch_up(0)) {
            return fail("click");
        }
        std::cout << "OK click " << x << "," << y << std::endl;
        return 0;
    }

    if (cmd == "text") {
        MaaNS::CtrlUnitNs::WlrInput input(client);
        if (!input.init() || !input.input_text(argv[3])) {
            return fail("input_text");
        }
        std::cout << "OK text" << std::endl;
        return 0;
    }

    if (cmd == "key") {
        const int key = std::atoi(argv[3]);
        MaaNS::CtrlUnitNs::WlrInput input(client);
        if (!input.init() || !input.key_down(key) || !input.key_up(key)) {
            return fail("key");
        }
        std::cout << "OK key " << key << std::endl;
        return 0;
    }

    return usage(argv[0]);
}
