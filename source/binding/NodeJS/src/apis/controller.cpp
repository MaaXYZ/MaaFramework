#include "controller.h"
#include "loader.h"

#include <MaaFramework/MaaAPI.h>
#ifdef MAA_JS_WITH_TOOLKIT
#include <MaaToolkit/MaaToolkitAPI.h>
#endif

#include "../foundation/spec.h"
#include "../utils/library.h"
#include "browser.h"
#include "buffer.h"
#include "callback.h"
#include "ext.h"
#include "ios.h"
#include "portal.h"
#ifdef MAA_JS_WITH_TOOLKIT
#include "win32_child_session.h"
#endif

namespace
{

[[maybe_unused]] [[noreturn]] void throw_toolkit_unavailable(const char* api)
{
    throw maajs::MaaError { std::format("{} is not available in AgentServer builds", api) };
}

} // namespace

maajs::ValueType ImageJobImpl::get()
{
    return source.Value()["cached_image"];
}

ImageJobImpl* ImageJobImpl::ctor(const maajs::CallbackInfo& info)
{
    auto job = new ImageJobImpl;
    job->source = maajs::PersistentObject(info[0].As<maajs::ObjectType>());
    job->id = maajs::JSConvert<uint64_t>::from_value(info[1]);
    return job;
}

void ImageJobImpl::init_proto(maajs::ObjectType proto, maajs::FunctionType)
{
    MAA_BIND_FUNC(proto, "get", ImageJobImpl::get);
}

maajs::ValueType load_image_job(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<ImageJobImpl>::init<JobImpl>(env, ctor, &ExtContext::get(env)->jobCtor);
    ExtContext::get(env)->imageJobCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

ControllerImpl::ControllerImpl(MaaController* ctrl, bool own)
    : controller(ctrl)
    , own(own)
{
}

ControllerImpl::~ControllerImpl()
{
    destroy();
}

void ControllerImpl::destroy()
{
    if (!controller) {
        return;
    }

    ExtContext::get(env)->controllers.del(controller);

    for (const auto& [id, ctx] : sinks) {
        MaaControllerRemoveSink(controller, id);
    }

    if (own) {
        MaaControllerDestroy(controller);
    }

    for (const auto& [_, ctx] : sinks) {
        delete ctx;
    }
    sinks.clear();

    controller = nullptr;
    own = false;
}

MaaSinkId ControllerImpl::add_sink(maajs::FunctionType sink)
{
    auto ctx = new maajs::CallbackContext(sink, "ControllerSink");
    auto id = MaaControllerAddSink(controller, ControllerSink, ctx);
    if (id != MaaInvalidId) {
        sinks[id] = ctx;
    }
    else {
        delete ctx;
    }
    return id;
}

void ControllerImpl::remove_sink(MaaSinkId id)
{
    if (auto it = sinks.find(id); it != sinks.end()) {
        MaaControllerRemoveSink(controller, id);
        delete it->second;
        sinks.erase(it);
    }
}

void ControllerImpl::clear_sinks()
{
    MaaControllerClearSinks(controller);
    for (const auto& [_, ctx] : sinks) {
        delete ctx;
    }
    sinks.clear();
}

void ControllerImpl::set_screenshot_target_long_side(int32_t value)
{
    if (!MaaControllerSetOption(controller, MaaCtrlOption_ScreenshotTargetLongSide, &value, sizeof(value))) {
        throw maajs::MaaError { "Controller set screenshot_target_long_side failed" };
    }
}

void ControllerImpl::set_screenshot_target_short_side(int32_t value)
{
    if (!MaaControllerSetOption(controller, MaaCtrlOption_ScreenshotTargetShortSide, &value, sizeof(value))) {
        throw maajs::MaaError { "Controller set screenshot_target_short_side failed" };
    }
}

void ControllerImpl::set_screenshot_target_expand(std::tuple<int32_t, int32_t> value)
{
    int32_t arr[2] = { std::get<0>(value), std::get<1>(value) };
    if (!MaaControllerSetOption(controller, MaaCtrlOption_ScreenshotTargetExpand, arr, sizeof(arr))) {
        throw maajs::MaaError { "Controller set screenshot_target_expand failed" };
    }
}

void ControllerImpl::set_screenshot_use_raw_size(bool value)
{
    if (!MaaControllerSetOption(controller, MaaCtrlOption_ScreenshotUseRawSize, &value, sizeof(value))) {
        throw maajs::MaaError { "Controller set screenshot_use_raw_size failed" };
    }
}

void ControllerImpl::set_screenshot_resize_method(int32_t value)
{
    if (!MaaControllerSetOption(controller, MaaCtrlOption_ScreenshotResizeMethod, &value, sizeof(value))) {
        throw maajs::MaaError { "Controller set screenshot_resize_method failed" };
    }
}

maajs::ValueType ControllerImpl::post_connection(maajs::ValueType self, maajs::EnvType)
{
    auto id = MaaControllerPostConnection(controller);
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_click(
    maajs::ValueType self,
    maajs::EnvType,
    int32_t x,
    int32_t y,
    maajs::OptionalParam<int32_t> contact,
    maajs::OptionalParam<int32_t> pressure)
{
    auto id = MaaControllerPostClickV2(controller, x, y, contact.value_or(0), pressure.value_or(1));
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_swipe(
    maajs::ValueType self,
    maajs::EnvType,
    int32_t x1,
    int32_t y1,
    int32_t x2,
    int32_t y2,
    int32_t duration,
    maajs::OptionalParam<int32_t> contact,
    maajs::OptionalParam<int32_t> pressure)
{
    auto id = MaaControllerPostSwipeV2(controller, x1, y1, x2, y2, duration, contact.value_or(0), pressure.value_or(1));
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_click_key(maajs::ValueType self, maajs::EnvType, int32_t keycode)
{
    auto id = MaaControllerPostClickKey(controller, keycode);
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_input_text(maajs::ValueType self, maajs::EnvType, std::string text)
{
    auto id = MaaControllerPostInputText(controller, text.c_str());
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_start_app(maajs::ValueType self, maajs::EnvType, std::string intent)
{
    auto id = MaaControllerPostStartApp(controller, intent.c_str());
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_stop_app(maajs::ValueType self, maajs::EnvType, std::string intent)
{
    auto id = MaaControllerPostStopApp(controller, intent.c_str());
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType
    ControllerImpl::post_touch_down(maajs::ValueType self, maajs::EnvType, int32_t contact, int32_t x, int32_t y, int32_t pressure)
{
    auto id = MaaControllerPostTouchDown(controller, contact, x, y, pressure);
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType
    ControllerImpl::post_touch_move(maajs::ValueType self, maajs::EnvType, int32_t contact, int32_t x, int32_t y, int32_t pressure)
{
    auto id = MaaControllerPostTouchMove(controller, contact, x, y, pressure);
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_touch_up(maajs::ValueType self, maajs::EnvType, int32_t contact)
{
    auto id = MaaControllerPostTouchUp(controller, contact);
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_relative_move(maajs::ValueType self, maajs::EnvType, int32_t dx, int32_t dy)
{
    auto id = MaaControllerPostRelativeMove(controller, dx, dy);
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

void ControllerImpl::set_mouse_lock_follow(bool enabled)
{
    if (!MaaControllerSetOption(controller, MaaCtrlOption_MouseLockFollow, &enabled, sizeof(enabled))) {
        throw maajs::MaaError { "Controller set mouse_lock_follow failed" };
    }
}

void ControllerImpl::set_background_managed_keys(std::vector<int32_t> keycodes)
{
    if (!MaaControllerSetOption(
            controller,
            MaaCtrlOption_BackgroundManagedKeys,
            keycodes.empty() ? nullptr : keycodes.data(),
            static_cast<MaaSize>(sizeof(int32_t) * keycodes.size()))) {
        throw maajs::MaaError { "Controller set background_managed_keys failed" };
    }
}

maajs::ValueType ControllerImpl::post_key_down(maajs::ValueType self, maajs::EnvType, int32_t keycode)
{
    auto id = MaaControllerPostKeyDown(controller, keycode);
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_key_up(maajs::ValueType self, maajs::EnvType, int32_t keycode)
{
    auto id = MaaControllerPostKeyUp(controller, keycode);
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_scroll(maajs::ValueType self, maajs::EnvType, int32_t dx, int32_t dy)
{
    auto id = MaaControllerPostScroll(controller, dx, dy);
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_inactive(maajs::ValueType self, maajs::EnvType)
{
    auto id = MaaControllerPostInactive(controller);
    return maajs::CallCtorHelper(ExtContext::get(env)->jobCtor, self, id);
}

maajs::ValueType ControllerImpl::post_screencap(maajs::ValueType self, maajs::EnvType)
{
    auto id = MaaControllerPostScreencap(controller);
    return maajs::CallCtorHelper(ExtContext::get(env)->imageJobCtor, self, id);
}

MaaStatus ControllerImpl::status(MaaCtrlId id)
{
    return MaaControllerStatus(controller, id);
}

maajs::PromiseType ControllerImpl::wait(MaaCtrlId id)
{
    auto worker = new maajs::AsyncWork<MaaStatus>(env, [handle = controller, id]() { return MaaControllerWait(handle, id); });
    worker->Queue();
    return worker->Promise();
}

bool ControllerImpl::get_connected()
{
    return MaaControllerConnected(controller);
}

std::optional<maajs::ArrayBufferType> ControllerImpl::get_cached_image()
{
    ImageBuffer buf;
    if (!MaaControllerCachedImage(controller, buf)) {
        return std::nullopt;
    }
    return buf.data(env);
}

std::optional<std::string> ControllerImpl::get_uuid()
{
    StringBuffer buf;
    if (!MaaControllerGetUuid(controller, buf)) {
        return std::nullopt;
    }
    return buf.str();
}

std::optional<std::tuple<int32_t, int32_t>> ControllerImpl::get_resolution()
{
    int32_t width = 0;
    int32_t height = 0;
    if (!MaaControllerGetResolution(controller, &width, &height)) {
        return std::nullopt;
    }
    return std::make_tuple(width, height);
}

std::optional<std::string> ControllerImpl::get_info()
{
    StringBuffer buf;
    if (!MaaControllerGetInfo(controller, buf)) {
        return std::nullopt;
    }
    return buf.str();
}

std::string ControllerImpl::to_string()
{
    return std::format(" handle = {:#018x}, {} ", reinterpret_cast<uintptr_t>(controller), own ? "owned" : "rented");
}

maajs::ValueType ControllerImpl::locate_object(maajs::EnvType env, MaaController* ctrl)
{
    if (auto obj = ExtContext::get(env)->controllers.find(ctrl)) {
        return *obj;
    }
    else {
        return maajs::CallCtorHelper(ExtContext::get(env)->controllerCtor, std::to_string(reinterpret_cast<uintptr_t>(ctrl)));
    }
}

void ControllerImpl::init_bind(maajs::ObjectType self)
{
    ExtContext::get(env)->controllers.add(controller, self);
}

void ControllerImpl::gc_mark(maajs::NativeMarkerFunc marker)
{
    for (const auto& [_, ctx] : sinks) {
        marker(ctx->fn);
    }
}

ControllerImpl* ControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    if (info.Length() == 1) {
        try {
            MaaController* handle = reinterpret_cast<MaaController*>(std::stoull(info[0].As<maajs::StringType>().Utf8Value()));
            return new ControllerImpl { handle, false };
        }
        catch (std::exception&) {
            return nullptr;
        }
    }
    return nullptr;
}

void ControllerImpl::init_proto(maajs::ObjectType proto, maajs::FunctionType)
{
    MAA_BIND_FUNC(proto, "destroy", ControllerImpl::destroy);
    MAA_BIND_FUNC(proto, "add_sink", ControllerImpl::add_sink);
    MAA_BIND_FUNC(proto, "remove_sink", ControllerImpl::remove_sink);
    MAA_BIND_SETTER(proto, "screenshot_target_long_side", ControllerImpl::set_screenshot_target_long_side);
    MAA_BIND_SETTER(proto, "screenshot_target_short_side", ControllerImpl::set_screenshot_target_short_side);
    MAA_BIND_SETTER(proto, "screenshot_target_expand", ControllerImpl::set_screenshot_target_expand);
    MAA_BIND_SETTER(proto, "screenshot_use_raw_size", ControllerImpl::set_screenshot_use_raw_size);
    MAA_BIND_SETTER(proto, "screenshot_resize_method", ControllerImpl::set_screenshot_resize_method);
    MAA_BIND_FUNC(proto, "clear_sinks", ControllerImpl::clear_sinks);
    MAA_BIND_FUNC(proto, "post_connection", ControllerImpl::post_connection);
    MAA_BIND_FUNC(proto, "post_click", ControllerImpl::post_click);
    MAA_BIND_FUNC(proto, "post_swipe", ControllerImpl::post_swipe);
    MAA_BIND_FUNC(proto, "post_click_key", ControllerImpl::post_click_key);
    MAA_BIND_FUNC(proto, "post_input_text", ControllerImpl::post_input_text);
    MAA_BIND_FUNC(proto, "post_start_app", ControllerImpl::post_start_app);
    MAA_BIND_FUNC(proto, "post_stop_app", ControllerImpl::post_stop_app);
    MAA_BIND_FUNC(proto, "post_touch_down", ControllerImpl::post_touch_down);
    MAA_BIND_FUNC(proto, "post_touch_move", ControllerImpl::post_touch_move);
    MAA_BIND_FUNC(proto, "post_touch_up", ControllerImpl::post_touch_up);
    MAA_BIND_FUNC(proto, "post_relative_move", ControllerImpl::post_relative_move);
    MAA_BIND_SETTER(proto, "mouse_lock_follow", ControllerImpl::set_mouse_lock_follow);
    MAA_BIND_SETTER(proto, "background_managed_keys", ControllerImpl::set_background_managed_keys);
    MAA_BIND_FUNC(proto, "post_key_down", ControllerImpl::post_key_down);
    MAA_BIND_FUNC(proto, "post_key_up", ControllerImpl::post_key_up);
    MAA_BIND_FUNC(proto, "post_scroll", ControllerImpl::post_scroll);
    MAA_BIND_FUNC(proto, "post_inactive", ControllerImpl::post_inactive);
    MAA_BIND_FUNC(proto, "post_screencap", ControllerImpl::post_screencap);
    MAA_BIND_FUNC(proto, "status", ControllerImpl::status);
    MAA_BIND_FUNC(proto, "wait", ControllerImpl::wait);
    MAA_BIND_GETTER(proto, "connected", ControllerImpl::get_connected);
    MAA_BIND_GETTER(proto, "cached_image", ControllerImpl::get_cached_image);
    MAA_BIND_GETTER(proto, "uuid", ControllerImpl::get_uuid);
    MAA_BIND_GETTER(proto, "resolution", ControllerImpl::get_resolution);
    MAA_BIND_GETTER(proto, "info", ControllerImpl::get_info);
}

maajs::ValueType load_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<ControllerImpl>::init(env, ctor);
    ExtContext::get(env)->controllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

std::string AdbControllerImpl::agent_path()
{
    // node_modules/@maaxyz/maa-node-{os}-{cpu}
    auto folder = get_library_path(reinterpret_cast<void*>(agent_path)).parent_path();
    // node_modules/@maaxyz/maa-node/agent
    return folder.parent_path().append("maa-node").append("agent").string();
}

maajs::PromiseType AdbControllerImpl::find(maajs::EnvType env, maajs::OptionalParam<std::string> adb)
{
#ifdef MAA_JS_WITH_TOOLKIT
    using Result = std::optional<std::vector<AdbDevice>>;
    auto worker = new maajs::AsyncWork<Result>(env, [adb]() -> Result {
        auto lst = MaaToolkitAdbDeviceListCreate();
        bool succ = false;
        if (adb) {
            succ = MaaToolkitAdbDeviceFindSpecified(adb->c_str(), lst);
        }
        else {
            succ = MaaToolkitAdbDeviceFind(lst);
        }
        if (!succ) {
            MaaToolkitAdbDeviceListDestroy(lst);
            return std::nullopt;
        }

        std::vector<AdbDevice> result;
        auto size = MaaToolkitAdbDeviceListSize(lst);
        result.reserve(size);
        for (size_t i = 0; i < size; i++) {
            auto dev = MaaToolkitAdbDeviceListAt(lst, i);
            result.push_back(
                std::make_tuple(
                    std::string(MaaToolkitAdbDeviceGetName(dev)),
                    std::string(MaaToolkitAdbDeviceGetAdbPath(dev)),
                    std::string(MaaToolkitAdbDeviceGetAddress(dev)),
                    MaaToolkitAdbDeviceGetScreencapMethods(dev),
                    MaaToolkitAdbDeviceGetInputMethods(dev),
                    std::string(MaaToolkitAdbDeviceGetConfig(dev))));
        }
        MaaToolkitAdbDeviceListDestroy(lst);

        return result;
    });
    worker->Queue();
    return worker->Promise();
#else
    std::ignore = env;
    std::ignore = adb;
    throw_toolkit_unavailable("AdbController.find");
#endif
}

AdbControllerImpl* AdbControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [adb_path, address, screencap_methods, input_methods, config, agent] = maajs::UnWrapArgs<AdbControllerCtorParam, void>(info);
    auto ctrl = MaaAdbControllerCreate(
        adb_path.c_str(),
        address.c_str(),
        screencap_methods,
        input_methods,
        config.c_str(),
        agent.value_or(agent_path()).c_str());
    if (!ctrl) {
        return nullptr;
    }
    return new AdbControllerImpl(ctrl, true);
}

void AdbControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType ctor)
{
    MAA_BIND_FUNC(ctor, "agent_path", agent_path);
    MAA_BIND_FUNC(ctor, "find", find);
}

maajs::ValueType load_adb_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<AdbControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->adbControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

maajs::PromiseType Win32ControllerImpl::start_child_session_provider(maajs::EnvType env)
{
#ifdef MAA_JS_WITH_TOOLKIT
    auto worker = new maajs::AsyncWork<std::optional<Win32ChildSession>>(env, Win32ChildSession::start);
    worker->Queue();
    return worker->Promise();
#else
    std::ignore = env;
    throw_toolkit_unavailable("Win32Controller.start_child_session_provider");
#endif
}

maajs::PromiseType Win32ControllerImpl::logoff_child_session(maajs::EnvType env)
{
#ifdef MAA_JS_WITH_TOOLKIT
    auto worker = new maajs::AsyncWork<bool>(env, [] { return MaaToolkitWin32ChildSessionLogoff() != 0; });
    worker->Queue();
    return worker->Promise();
#else
    std::ignore = env;
    throw_toolkit_unavailable("Win32Controller.logoff_child_session");
#endif
}

maajs::PromiseType Win32ControllerImpl::find(maajs::EnvType env)
{
#ifdef MAA_JS_WITH_TOOLKIT
    using Result = std::optional<std::vector<Win32Device>>;
    auto worker = new maajs::AsyncWork<Result>(env, []() -> Result {
        auto lst = MaaToolkitDesktopWindowListCreate();
        if (!MaaToolkitDesktopWindowFindAll(lst)) {
            MaaToolkitDesktopWindowListDestroy(lst);
            return std::nullopt;
        }

        std::vector<Win32Device> result;
        auto size = MaaToolkitDesktopWindowListSize(lst);
        result.reserve(size);
        for (size_t i = 0; i < size; i++) {
            auto dev = MaaToolkitDesktopWindowListAt(lst, i);
            result.push_back(
                std::make_tuple(
                    reinterpret_cast<uintptr_t>(MaaToolkitDesktopWindowGetHandle(dev)),
                    std::string(MaaToolkitDesktopWindowGetClassName(dev)),
                    std::string(MaaToolkitDesktopWindowGetWindowName(dev))));
        }
        MaaToolkitDesktopWindowListDestroy(lst);

        return result;
    });
    worker->Queue();
    return worker->Promise();
#else
    std::ignore = env;
    throw_toolkit_unavailable("Win32Controller.find");
#endif
}

Win32ControllerImpl* Win32ControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [hwnd, screencap_method, mouse_method, keyboard_method] = maajs::UnWrapArgs<Win32ControllerCtorParam, void>(info);
    auto ctrl = MaaWin32ControllerCreate(reinterpret_cast<void*>(hwnd.value_or(0)), screencap_method, mouse_method, keyboard_method);
    if (!ctrl) {
        return nullptr;
    }
    return new Win32ControllerImpl(ctrl, true);
}

void Win32ControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType ctor)
{
    MAA_BIND_FUNC(ctor, "find", find);
    MAA_BIND_FUNC(ctor, "start_child_session_provider", start_child_session_provider);
    MAA_BIND_FUNC(ctor, "logoff_child_session", logoff_child_session);
}

maajs::ValueType load_win32_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<Win32ControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->win32ControllerCtor = maajs::PersistentFunction(ctor);
#ifdef MAA_JS_WITH_TOOLKIT
    maajs::FunctionType session_ctor;
    maajs::NativeClass<Win32ChildSessionImpl>::init(env, session_ctor);
    ExtContext::get(env)->win32ChildSessionCtor = maajs::PersistentFunction(session_ctor);
#endif
    return ctor;
}

PlayCoverControllerImpl* PlayCoverControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [address, uuid] = maajs::UnWrapArgs<PlayCoverControllerCtorParam, void>(info);
    auto ctrl = MaaPlayCoverControllerCreate(address.c_str(), uuid.c_str());
    if (!ctrl) {
        return nullptr;
    }
    return new PlayCoverControllerImpl(ctrl, true);
}

void PlayCoverControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType)
{
}

maajs::ValueType load_playcover_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<PlayCoverControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->playcoverControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

maajs::PromiseType MacOSControllerImpl::find(maajs::EnvType env)
{
#ifdef MAA_JS_WITH_TOOLKIT
    using Result = std::optional<std::vector<MacOSDevice>>;
    auto worker = new maajs::AsyncWork<Result>(env, []() -> Result {
        auto lst = MaaToolkitDesktopWindowListCreate();
        if (!MaaToolkitDesktopWindowFindAll(lst)) {
            MaaToolkitDesktopWindowListDestroy(lst);
            return std::nullopt;
        }

        std::vector<MacOSDevice> result;
        auto size = MaaToolkitDesktopWindowListSize(lst);
        result.reserve(size);
        for (size_t i = 0; i < size; i++) {
            auto dev = MaaToolkitDesktopWindowListAt(lst, i);
            result.push_back(
                std::make_tuple(
                    reinterpret_cast<uintptr_t>(MaaToolkitDesktopWindowGetHandle(dev)),
                    std::string(MaaToolkitDesktopWindowGetClassName(dev)),
                    std::string(MaaToolkitDesktopWindowGetWindowName(dev))));
        }
        MaaToolkitDesktopWindowListDestroy(lst);

        return result;
    });
    worker->Queue();
    return worker->Promise();
#else
    std::ignore = env;
    throw_toolkit_unavailable("MacOSController.find");
#endif
}

MacOSControllerImpl* MacOSControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [window_id, screencap_method, input_method] = maajs::UnWrapArgs<MacOSControllerCtorParam, void>(info);
    auto ctrl = MaaMacOSControllerCreate(window_id, screencap_method, input_method);
    if (!ctrl) {
        return nullptr;
    }
    return new MacOSControllerImpl(ctrl, true);
}

void MacOSControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType ctor)
{
    MAA_BIND_FUNC(ctor, "find", find);
}

maajs::ValueType load_macos_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<MacOSControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->macosControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

maajs::PromiseType LinuxControllerImpl::find_wlr_compositor(maajs::EnvType env)
{
#ifdef MAA_JS_WITH_TOOLKIT
    using Result = std::optional<std::vector<WlRootsCompositor>>;
    auto worker = new maajs::AsyncWork<Result>(env, []() -> Result {
        auto lst = MaaToolkitDesktopWindowListCreate();
        if (!MaaToolkitDesktopWindowFindAll(lst)) {
            MaaToolkitDesktopWindowListDestroy(lst);
            return std::nullopt;
        }

        std::vector<WlRootsCompositor> result;
        auto size = MaaToolkitDesktopWindowListSize(lst);
        result.reserve(size);
        for (size_t i = 0; i < size; i++) {
            auto dev = MaaToolkitDesktopWindowListAt(lst, i);
            result.push_back(
                std::make_tuple(
                    reinterpret_cast<uint64_t>(MaaToolkitDesktopWindowGetHandle(dev)),
                    std::string(MaaToolkitDesktopWindowGetClassName(dev)),
                    std::string(MaaToolkitDesktopWindowGetWindowName(dev))));
        }
        MaaToolkitDesktopWindowListDestroy(lst);

        return result;
    });
    worker->Queue();
    return worker->Promise();
#else
    std::ignore = env;
    throw_toolkit_unavailable("LinuxController.find_wlr_compositor");
#endif
}

maajs::PromiseType LinuxControllerImpl::find_gamescope_instances(maajs::EnvType env)
{
#ifdef MAA_JS_WITH_TOOLKIT
    using Result = std::optional<std::vector<GamescopeInstance>>;
    auto worker = new maajs::AsyncWork<Result>(env, []() -> Result {
        auto lst = MaaToolkitGamescopeInstanceListCreate();
        if (!MaaToolkitGamescopeInstanceFindAll(lst)) {
            MaaToolkitGamescopeInstanceListDestroy(lst);
            return std::nullopt;
        }

        std::vector<GamescopeInstance> result;
        auto size = MaaToolkitGamescopeInstanceListSize(lst);
        result.reserve(size);
        for (size_t i = 0; i < size; i++) {
            auto instance = MaaToolkitGamescopeInstanceListAt(lst, i);
            result.push_back(
                std::make_tuple(
                    MaaToolkitGamescopeInstanceGetDisplayNo(instance),
                    MaaToolkitGamescopeInstanceGetPipeWireNodeId(instance),
                    std::string(MaaToolkitGamescopeInstanceGetEisSocketPath(instance))));
        }
        MaaToolkitGamescopeInstanceListDestroy(lst);

        return result;
    });
    worker->Queue();
    return worker->Promise();
#else
    std::ignore = env;
    throw_toolkit_unavailable("LinuxController.find_gamescope_instances");
#endif
}

LinuxControllerImpl* LinuxControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [config_json] = maajs::UnWrapArgs<LinuxControllerCtorParam, void>(info);
    auto ctrl = MaaLinuxControllerCreate(config_json.c_str());
    if (!ctrl) {
        return nullptr;
    }
    return new LinuxControllerImpl(ctrl, true);
}

maajs::ValueType LinuxControllerImpl::create_portal_helper(maajs::EnvType env)
{
#ifdef MAA_JS_WITH_TOOLKIT
    return maajs::CallCtorHelper(*ExtContext::get(env)->portalHelperCtor);
#else
    std::ignore = env;
    throw_toolkit_unavailable("LinuxController.create_portal_helper");
#endif
}

void LinuxControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType ctor)
{
    MAA_BIND_FUNC(ctor, "find_wlr_compositor", find_wlr_compositor);
    MAA_BIND_FUNC(ctor, "find_gamescope_instances", find_gamescope_instances);
    MAA_BIND_FUNC(ctor, "create_portal_helper", create_portal_helper);
}

maajs::ValueType load_linux_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<LinuxControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->linuxControllerCtor = maajs::PersistentFunction(ctor);
#ifdef MAA_JS_WITH_TOOLKIT
    maajs::FunctionType helper_ctor;
    maajs::NativeClass<PortalHelperImpl>::init(env, helper_ctor);
    ExtContext::get(env)->portalHelperCtor = maajs::PersistentFunction(helper_ctor);
#endif
    return ctor;
}

maajs::PromiseType BrowserControllerImpl::find(maajs::EnvType env, maajs::OptionalParam<maajs::ObjectType> connection)
{
#ifdef MAA_JS_WITH_TOOLKIT
    BrowserConnectionParam options(connection.value_or(maajs::ObjectType::New(env)));
    auto worker =
        new maajs::AsyncWork<std::optional<std::vector<BrowserPage>>>(env, [options = std::move(options)] { return options.find_pages(); });
    worker->Queue();
    return worker->Promise();
#else
    std::ignore = env;
    std::ignore = connection;
    throw_toolkit_unavailable("BrowserController.find");
#endif
}

BrowserControllerImpl* BrowserControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [target, connection, input] = maajs::UnWrapArgs<BrowserControllerCtorParam, void>(info);
    if (target.find('\0') != std::string::npos) {
        throw maajs::MaaError { "Browser target ID contains a NUL character" };
    }
    BrowserConnectionParam options(connection.value_or(maajs::ObjectType::New(info.Env())));
    auto params = options.native();
    auto* ctrl = MaaBrowserControllerCreate(target.c_str(), &params, input.value_or(MaaBrowserInputMethod_Default));
    return ctrl ? new BrowserControllerImpl(ctrl, true) : nullptr;
}

void BrowserControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType ctor)
{
    MAA_BIND_FUNC(ctor, "find", find);
}

maajs::ValueType load_browser_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<BrowserControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->browserControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

maajs::PromiseType IOSControllerImpl::find(
    maajs::EnvType env,
    maajs::OptionalParam<int32_t> timeout_ms,
    maajs::OptionalParam<std::string> config,
    maajs::OptionalParam<MaaIOSConnectionMethod> connection_method)
{
#ifdef MAA_JS_WITH_TOOLKIT
    const auto timeout = timeout_ms.value_or(3000);
    if (timeout < 0 || timeout > 60000) {
        throw maajs::MaaError { "timeout_ms must be between 0 and 60000" };
    }
    const auto method = connection_method.value_or(MaaIOSConnectionMethod_Auto);
    using Result = std::optional<std::vector<IOSDevice>>;
    auto worker = new maajs::AsyncWork<Result>(env, [timeout, method, settings = config.value_or("{}")] {
        return find_ios_devices(timeout, method, settings);
    });
    worker->Queue();
    return worker->Promise();
#else
    std::ignore = env;
    std::ignore = timeout_ms;
    std::ignore = config;
    std::ignore = connection_method;
    throw_toolkit_unavailable("IOSController.find");
#endif
}

IOSControllerImpl* IOSControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [udid, methods, connection, config] = maajs::UnWrapArgs<IOSControllerCtorParam, void>(info);
    if (udid.empty() || udid.find('\0') != std::string::npos) {
        throw maajs::MaaError { "A nonempty iOS UDID without NUL is required" };
    }
    auto ctrl = MaaIOSControllerCreate(
        udid.c_str(),
        methods.value_or(MaaIOSScreencapMethod_Default),
        connection.value_or(MaaIOSConnectionMethod_Auto),
        config.value_or("{}").c_str());
    return ctrl ? new IOSControllerImpl(ctrl, true) : nullptr;
}

void IOSControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType ctor)
{
    MAA_BIND_FUNC(ctor, "find", find);
}

maajs::ValueType load_ios_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<IOSControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->iosControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

HarmonyOSControllerImpl* HarmonyOSControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [hdc_path, hdc_serial, screencap_methods, input_methods, config, agent_path] =
        maajs::UnWrapArgs<HarmonyOSControllerCtorParam, void>(info);
    auto ctrl = MaaHarmonyOSControllerCreate(
        hdc_path.c_str(),
        hdc_serial.c_str(),
        screencap_methods.value_or(MaaHarmonyOSScreencapMethod_Default),
        input_methods.value_or(MaaHarmonyOSInputMethod_Default),
        config.value_or("{}").c_str(),
        agent_path.value_or("").c_str());
    return ctrl ? new HarmonyOSControllerImpl(ctrl, true) : nullptr;
}

#ifdef MAA_JS_WITH_TOOLKIT
namespace
{
std::optional<std::vector<HarmonyOSDevice>> find_harmonyos_devices(const std::optional<std::string>& hdc)
{
    auto lst = MaaToolkitHarmonyOSDeviceListCreate();
    const bool succ = hdc ? MaaToolkitHarmonyOSDeviceFindSpecified(hdc->c_str(), lst) : MaaToolkitHarmonyOSDeviceFind(lst);
    if (!succ) {
        MaaToolkitHarmonyOSDeviceListDestroy(lst);
        return std::nullopt;
    }

    std::vector<HarmonyOSDevice> result;
    const auto size = MaaToolkitHarmonyOSDeviceListSize(lst);
    result.reserve(size);
    for (size_t i = 0; i < size; i++) {
        const auto* dev = MaaToolkitHarmonyOSDeviceListAt(lst, i);
        result.push_back(
            std::make_tuple(
                std::string(MaaToolkitHarmonyOSDeviceGetName(dev)),
                std::string(MaaToolkitHarmonyOSDeviceGetHdcPath(dev)),
                std::string(MaaToolkitHarmonyOSDeviceGetHdcSerial(dev)),
                MaaToolkitHarmonyOSDeviceGetScreencapMethods(dev),
                MaaToolkitHarmonyOSDeviceGetInputMethods(dev),
                std::string(MaaToolkitHarmonyOSDeviceGetConfig(dev))));
    }
    MaaToolkitHarmonyOSDeviceListDestroy(lst);
    return result;
}
} // namespace
#endif

maajs::PromiseType HarmonyOSControllerImpl::find(maajs::EnvType env, maajs::OptionalParam<std::string> hdc)
{
#ifdef MAA_JS_WITH_TOOLKIT
    using Result = std::optional<std::vector<HarmonyOSDevice>>;
    auto worker = new maajs::AsyncWork<Result>(env, [hdc]() -> Result { return find_harmonyos_devices(hdc); });
    worker->Queue();
    return worker->Promise();
#else
    std::ignore = env;
    std::ignore = hdc;
    throw_toolkit_unavailable("HarmonyOSController.find");
#endif
}

void HarmonyOSControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType ctor)
{
    MAA_BIND_FUNC(ctor, "find", find);
}

maajs::ValueType load_harmonyos_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<HarmonyOSControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->harmonyosControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

GamepadControllerImpl* GamepadControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [hwnd, gamepad_type, screencap_method] = maajs::UnWrapArgs<GamepadControllerCtorParam, void>(info);
    auto ctrl = MaaGamepadControllerCreate(reinterpret_cast<void*>(hwnd.value_or(0)), gamepad_type, screencap_method);
    if (!ctrl) {
        return nullptr;
    }
    return new GamepadControllerImpl(ctrl, true);
}

void GamepadControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType)
{
}

maajs::ValueType load_gamepad_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<GamepadControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->gamepadControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

CustomControllerContext::~CustomControllerContext()
{
    for (const auto& [_, ctx] : callbacks) {
        delete ctx;
    }
}

void CustomControllerContext::add_bind(
    maajs::EnvType env,
    std::string name,
    std::string func_name,
    int argc,
    std::shared_ptr<maajs::ObjectRefType> actor,
    std::function<maajs::ValueType(maajs::EnvType)> fallback)
{
    callbacks[name] = new maajs::CallbackContext(
        maajs::MakeFunction(
            env,
            func_name.c_str(),
            argc,
            [actor, name, fallback](const auto& info) -> maajs::ValueType {
                auto func = actor->Value()[name].AsValue();
                if (func.IsFunction()) {
                    std::vector<maajs::ValueType> args;
                    args.reserve(info.Length());
                    for (size_t i = 0; i < info.Length(); i++) {
                        args.push_back(info[i]);
                    }
                    return func.As<maajs::FunctionType>().Call(actor->Value(), args);
                }
                else {
                    return fallback(info.Env());
                }
            },
            actor),
        func_name.c_str());
}

void CustomControllerContext::gc_mark(maajs::NativeMarkerFunc marker)
{
    for (const auto& [_, ctx] : callbacks) {
        marker(ctx->fn);
    }
}

void CustomControllerImpl::gc_mark(maajs::NativeMarkerFunc marker)
{
    ControllerImpl::gc_mark(marker);

    if (actor) {
        marker(actor->Value());
    }
    if (context) {
        context->gc_mark(marker);
    }
}

CustomControllerImpl* CustomControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    if (info.Length() > 0 && info[0].IsString()) {
        using LibraryArgs = std::tuple<std::string, maajs::OptionalParam<std::string>>;
        auto [path, config] = maajs::UnWrapArgs<LibraryArgs, void>(info);
        auto json = config.value_or("{}");
        if (path.find('\0') != std::string::npos || json.find('\0') != std::string::npos) {
            throw maajs::MaaError { "library_path and config must not contain a NUL character" };
        }

        auto ctrl = MaaCustomControllerCreateFromLibrary(path.c_str(), json.c_str());
        return ctrl ? new CustomControllerImpl(ctrl, true) : nullptr;
    }

    if (info.Length() != 1) {
        return nullptr;
    }

    auto actor = std::make_shared<maajs::ObjectRefType>(maajs::PersistentObject(info[0].As<maajs::ObjectType>()));
    auto context = std::make_unique<CustomControllerContext>();
    auto ctrl = MaaCustomControllerCreateV2(&CustomCallbacks, context.get(), MAA_CUSTOM_CONTROLLER_ABI_VERSION, sizeof(CustomCallbacks));
    if (!ctrl) {
        return nullptr;
    }

    auto ret_false = [](maajs::EnvType env2) {
        return maajs::BooleanType::New(env2, false);
    };
    auto ret_true = [](maajs::EnvType env2) {
        return maajs::BooleanType::New(env2, true);
    };
    auto ret_null = [](maajs::EnvType env2) {
        return env2.Null();
    };

    context->add_bind(info.Env(), "connect", "CustomConnect", 0, actor, ret_false);
    // context->add_bind(info.Env(), "connected", "CustomConnected", 0, actor, ret_true);
    context->add_bind(info.Env(), "request_uuid", "CustomRequestUuid", 0, actor, ret_null);
    context->add_bind(info.Env(), "get_features", "CustomGetFeatures", 0, actor, ret_null);
    context->add_bind(info.Env(), "start_app", "CustomStartApp", 1, actor, ret_false);
    context->add_bind(info.Env(), "stop_app", "CustomStopApp", 1, actor, ret_false);
    context->add_bind(info.Env(), "screencap", "CustomScreencap", 0, actor, ret_null);
    context->add_bind(info.Env(), "click", "CustomClick", 2, actor, ret_false);
    context->add_bind(info.Env(), "swipe", "CustomSwipe", 5, actor, ret_false);
    context->add_bind(info.Env(), "touch_down", "CustomTouchDown", 4, actor, ret_false);
    context->add_bind(info.Env(), "touch_move", "CustomTouchMove", 4, actor, ret_false);
    context->add_bind(info.Env(), "touch_up", "CustomTouchUp", 1, actor, ret_false);
    context->add_bind(info.Env(), "click_key", "CustomClickKey", 1, actor, ret_false);
    context->add_bind(info.Env(), "input_text", "CustomInputText", 1, actor, ret_false);
    context->add_bind(info.Env(), "key_down", "CustomKeyDown", 1, actor, ret_false);
    context->add_bind(info.Env(), "key_up", "CustomKeyUp", 1, actor, ret_false);
    context->add_bind(info.Env(), "scroll", "CustomScroll", 2, actor, ret_false);
    context->add_bind(info.Env(), "relative_move", "CustomRelativeMove", 2, actor, ret_false);
    context->add_bind(info.Env(), "shell", "CustomShell", 2, actor, ret_null);
    context->add_bind(info.Env(), "inactive", "CustomInactive", 0, actor, ret_true);
    context->add_bind(info.Env(), "get_info", "CustomGetInfo", 0, actor, ret_null);

    auto impl = new CustomControllerImpl(ctrl, true);
    impl->actor = actor;
    impl->context = std::move(context);
    return impl;
}

void CustomControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType)
{
}

maajs::ValueType load_custom_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<CustomControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->customControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

IpcControllerImpl* IpcControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [connection] = maajs::UnWrapArgs<std::tuple<std::string>, void>(info);
    if (connection.find('\0') != std::string::npos) {
        throw maajs::MaaError { "connection contains a NUL character" };
    }
    auto* ctrl = MaaIpcControllerCreate(connection.c_str());
    return ctrl ? new IpcControllerImpl(ctrl, true) : nullptr;
}

maajs::ValueType load_ipc_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<IpcControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->ipcControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

DbgControllerImpl* DbgControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [read_path] = maajs::UnWrapArgs<DbgControllerCtorParam, void>(info);
    auto ctrl = MaaDbgControllerCreate(read_path.c_str());
    if (!ctrl) {
        return nullptr;
    }
    return new DbgControllerImpl(ctrl, true);
}

void DbgControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType)
{
}

maajs::ValueType load_dbg_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<DbgControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->dbgControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

RecordControllerImpl* RecordControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [inner_ctrl, recording_path] = maajs::UnWrapArgs<RecordControllerCtorParam, void>(info);
    if (!inner_ctrl || !inner_ctrl->controller) {
        return nullptr;
    }
    auto ctrl = MaaRecordControllerCreate(inner_ctrl->controller, recording_path.c_str());
    if (!ctrl) {
        return nullptr;
    }
    return new RecordControllerImpl(ctrl, true);
}

void RecordControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType)
{
}

maajs::ValueType load_record_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<RecordControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->recordControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

ReplayControllerImpl* ReplayControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [recording_path] = maajs::UnWrapArgs<ReplayControllerCtorParam, void>(info);
    auto ctrl = MaaReplayControllerCreate(recording_path.c_str());
    if (!ctrl) {
        return nullptr;
    }
    return new ReplayControllerImpl(ctrl, true);
}

void ReplayControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType)
{
}

maajs::ValueType load_replay_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<ReplayControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->replayControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

WlRootsControllerImpl* WlRootsControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [wlr_socket_path, use_win32_vk_code] = maajs::UnWrapArgs<WlRootsControllerCtorParam, void>(info);
    auto ctrl = MaaWlRootsControllerCreate(wlr_socket_path.c_str(), use_win32_vk_code.value_or(false));
    if (!ctrl) {
        return nullptr;
    }
    return new WlRootsControllerImpl(ctrl, true);
}

maajs::PromiseType WlRootsControllerImpl::find(maajs::EnvType env)
{
    return LinuxControllerImpl::find_wlr_compositor(env);
}

void WlRootsControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType ctor)
{
    MAA_BIND_FUNC(ctor, "find", find);
}

maajs::ValueType load_wlroots_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<WlRootsControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->wlrootsControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}

KWinControllerImpl* KWinControllerImpl::ctor(const maajs::CallbackInfo& info)
{
    auto [device_node, screen_width, screen_height, use_win32_vk_code] = maajs::UnWrapArgs<KWinControllerCtorParam, void>(info);
    auto ctrl = MaaKWinControllerCreate(device_node.c_str(), screen_width, screen_height, use_win32_vk_code.value_or(false));
    if (!ctrl) {
        return nullptr;
    }
    return new KWinControllerImpl(ctrl, true);
}

void KWinControllerImpl::init_proto(maajs::ObjectType, maajs::FunctionType)
{
}

maajs::ValueType load_kwin_controller(maajs::EnvType env)
{
    maajs::FunctionType ctor;
    maajs::NativeClass<KWinControllerImpl>::init<ControllerImpl>(env, ctor, &ExtContext::get(env)->controllerCtor);
    ExtContext::get(env)->kwinControllerCtor = maajs::PersistentFunction(ctor);
    return ctor;
}
