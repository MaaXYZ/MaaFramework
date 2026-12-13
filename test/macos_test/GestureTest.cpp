#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>

#include "Controller/ControllerAgent.h"
#include "Input/GestureInput.h"
#include "MaaFramework/Instance/MaaController.h"
#include "Manager/MacOSControlUnitMgr.h"

using namespace MAA_CTRL_NS;
using namespace MAA_CTRL_UNIT_NS;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

static void check(bool ok, const char* message)
{
    if (!ok) {
        std::cerr << message << std::endl;
        std::exit(1);
    }
}

struct Event
{
    CGScrollPhase phase;
    double x;
    double y;
    Clock::time_point time;
};

class TestInput : public GestureInput
{
public:
    TestInput()
        : GestureInput(0)
    {
    }

    std::vector<Event> events;
    bool fail_end = false;
    std::function<void(CGScrollPhase, double, double)> on_event;

private:
    bool post_gesture(CGScrollPhase phase, double x, double y, double, double) override
    {
        if (on_event) {
            on_event(phase, x, y);
        }
        events.push_back({ phase, x, y, Clock::now() });
        return !(fail_end && phase == kCGScrollPhaseEnded);
    }
};

class TestUnit : public MacOSControlUnitMgr
{
public:
    TestUnit()
        : MacOSControlUnitMgr(0, MaaMacOSScreencapMethod_None, MaaMacOSInputMethod_Gesture)
    {
    }

    TestInput input;

    MaaControllerFeature get_features() const override { return input.get_features() | MaaControllerFeature_NoScalingTouchPoints; }

    bool touch_down(int c, int x, int y, int p) override { return input.touch_down(c, x, y, p); }

    bool touch_move(int c, int x, int y, int p) override { return input.touch_move(c, x, y, p); }

    bool touch_up(int c) override { return input.touch_up(c); }

    bool scroll(int dx, int dy) override { return input.scroll(dx, dy); }
};

static void test_release_retry(ControllerAgent& controller, TestInput& input)
{
    input.fail_end = true;
    check(!controller.click({ }), "failed automatic release reported success");
    check(!controller.touch_move({ }), "move allowed after failed release");
    check(!controller.touch_down({ }), "new down allowed while release still fails");
    input.fail_end = false;
    check(controller.touch_down({ }), "next down did not recover");
    check(controller.touch_move({ }) && controller.touch_up({ }), "next gesture did not complete");

    std::vector<CGScrollPhase> phases;
    for (const auto& e : input.events) {
        phases.push_back(e.phase);
    }
    check(
        phases
            == std::vector<CGScrollPhase> { kCGScrollPhaseBegan,
                                            kCGScrollPhaseEnded,
                                            kCGScrollPhaseEnded,
                                            kCGScrollPhaseEnded,
                                            kCGScrollPhaseBegan,
                                            kCGScrollPhaseChanged,
                                            kCGScrollPhaseEnded },
        "incorrect release retry order");
}

static void test_swipe(ControllerAgent& controller, TestInput& input)
{
    SwipeParam path { .begin = { 10, 20 }, .end = { { 100, 80 } }, .duration = { 50 } };
    input.events.clear();
    path.only_hover = true;
    check(!controller.swipe(path), "accepted hover");
    check(input.events.empty(), "hover sent events");
    check(!controller.scroll({ .point = { 10, 20 }, .dx = 0, .dy = 120 }), "accepted scroll");
    check(input.events.empty(), "scroll sent events");
    path.only_hover = false;

    check(controller.swipe(path), "swipe failed");
    const auto& e = input.events;
    check(e.size() >= 3 && e.front().phase == kCGScrollPhaseBegan && e.back().phase == kCGScrollPhaseEnded, "wrong event sequence");
    const auto& last_move = e[e.size() - 2];
    check(last_move.phase == kCGScrollPhaseChanged && last_move.x == 100 && last_move.y == 80, "missed endpoint");

    input.events.clear();
    check(!controller.multi_swipe({ { path, path } }), "accepted multiple paths");
    check(controller.touch_down({ }) && controller.touch_up({ }), "input blocked after rejected multi swipe");
}

static void test_stop_during(ControllerAgent& controller, TestInput& input, CGScrollPhase phase)
{
    input.events.clear();
    std::promise<void> entered, resume;
    auto gate = resume.get_future();
    input.on_event = [&](CGScrollPhase current, double, double) {
        if (current == phase) {
            entered.set_value();
            gate.wait();
        }
    };
    auto id = controller.post_swipe(0, 0, 20, 20, 200, 0, 1);
    check(entered.get_future().wait_for(2s) == std::future_status::ready, "swipe did not start");
    auto stop = std::async(std::launch::async, [&] { controller.post_stop(); });
    // Keep the worker inside event delivery until stop has cleared the action queue.
    const auto deadline = Clock::now() + 2s;
    while (controller.status(id) != MaaStatus_Invalid) {
        check(Clock::now() < deadline, "stop did not clear the queue");
        std::this_thread::yield();
    }
    resume.set_value();
    stop.get();
    while (controller.running()) {
        std::this_thread::yield();
    }
    input.on_event = { };
    const auto& e = input.events;
    check(e.front().phase == kCGScrollPhaseBegan && e.back().phase == kCGScrollPhaseEnded, "stop left gesture active");
    check(
        std::count_if(e.begin(), e.end(), [](const Event& event) { return event.phase == kCGScrollPhaseEnded; }) == 1,
        "duplicate release");
    check(controller.touch_down({ }) && controller.touch_up({ }), "input blocked after stop");
}

static void test_click_after_stop(ControllerAgent& controller, TestInput& input)
{
    input.events.clear();
    std::promise<void> endpoint;
    bool reached = false;
    input.on_event = [&](CGScrollPhase phase, double x, double y) {
        if (!reached && phase == kCGScrollPhaseChanged && x == 20 && y == 20) {
            reached = true;
            endpoint.set_value();
        }
    };
    controller.post_swipe(0, 0, 20, 20, 50, 0, 1);
    check(endpoint.get_future().wait_for(2s) == std::future_status::ready, "swipe did not reach the endpoint");
    const auto stop_at = Clock::now();
    controller.post_stop();
    while (controller.running()) {
        check(Clock::now() - stop_at < 100ms, "worker kept waiting after stop near the endpoint");
        std::this_thread::yield();
    }
    input.on_event = { };
    auto id = controller.post_click(10, 10, 0, 1);
    check(id != MaaInvalidId, "click rejected after stop");
    check(controller.wait(id) == MaaStatus_Succeeded, "click after stop failed");
}

int main()
{
    auto unit = std::make_shared<TestUnit>();
    ControllerAgent controller(unit);
    test_release_retry(controller, unit->input);
    test_swipe(controller, unit->input);
    test_stop_during(controller, unit->input, kCGScrollPhaseBegan);
    test_stop_during(controller, unit->input, kCGScrollPhaseChanged);
    test_click_after_stop(controller, unit->input);
    std::cout << "Gesture regression tests passed\n";
}
