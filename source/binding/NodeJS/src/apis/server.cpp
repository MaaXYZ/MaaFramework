#include "loader.h"

#include <format>

#include <MaaAgentServer/MaaAgentServerAPI.h>

#include "../foundation/spec.h"
#include "callback.h"
#include "controller.h"
#include "ext.h"

struct ServerControllerSession : std::enable_shared_from_this<ServerControllerSession>
{
    std::vector<std::unique_ptr<CustomControllerContext>> controllers;
    std::map<size_t, maajs::PromiseType::Deferred> pending;
    size_t next_id = 0;
    bool started = false;
    bool stopping = false;

    maajs::PromiseType wait_for_callback(maajs::PromiseType promise)
    {
        auto env = promise.Env();
        auto deferred = maajs::PromiseType::Deferred::New(env);
        const auto id = ++next_id;
        pending.emplace(id, deferred);
        auto settle = [self = weak_from_this(), id](bool success, maajs::ValueType value) {
            if (auto session = self.lock()) {
                auto entry = session->pending.extract(id);
                if (entry) {
                    if (success) {
                        entry.mapped().Resolve(value);
                    }
                    else {
                        entry.mapped().Reject(value);
                    }
                }
            }
        };
        promise.Then(
            maajs::FunctionType::New(env, [settle](const maajs::CallbackInfo& info) { settle(true, info[0]); }),
            maajs::FunctionType::New(env, [settle](const maajs::CallbackInfo& info) { settle(false, info[0]); }));
        if (stopping) {
            settle(false, env.Undefined());
        }
        return deferred.Promise();
    }

    void cancel_callbacks(maajs::EnvType env)
    {
        stopping = true;
        for (auto& [_, deferred] : pending) {
            deferred.Reject(env.Undefined());
        }
        pending.clear();
    }
};

static void register_custom_recognition(maajs::EnvType env, std::string key, maajs::FunctionType func)
{
    if (key.empty()) {
        throw maajs::MaaError { "Custom name must not be empty" };
    }

    auto ctx = std::make_unique<maajs::CallbackContext>(func, "CustomReco");
    if (!MaaAgentServerRegisterCustomRecognition(key.c_str(), CustomReco, ctx.get())) {
        throw maajs::MaaError { std::format("Custom name is already registered: '{}'", key) };
    }
    ExtContext::get(env)->globalCallbacks.push_back(std::move(ctx));
}

static void register_custom_action(maajs::EnvType env, std::string key, maajs::FunctionType func)
{
    if (key.empty()) {
        throw maajs::MaaError { "Custom name must not be empty" };
    }

    auto ctx = std::make_unique<maajs::CallbackContext>(func, "CustomAct");
    if (!MaaAgentServerRegisterCustomAction(key.c_str(), CustomAct, ctx.get())) {
        throw maajs::MaaError { std::format("Custom name is already registered: '{}'", key) };
    }
    ExtContext::get(env)->globalCallbacks.push_back(std::move(ctx));
}

static void register_custom_controller(maajs::EnvType env, std::string name, maajs::ObjectType actor)
{
    if (name.empty()) {
        throw maajs::MaaError { "Custom name must not be empty" };
    }
    auto ctx = CustomControllerContext::create(actor);
    ctx->add_bind("connected", "CustomConnected", 0, [](maajs::EnvType env) { return maajs::BooleanType::New(env, true); });
    auto* owner = ExtContext::get(env);
    if (owner->serverStarting || !MaaAgentServerRegisterCustomController(name.c_str(), &CustomCallbacks, ctx.get())) {
        throw maajs::MaaError { std::format("Failed to register custom controller '{}'", name) };
    }
    if (!owner->controllerSession || owner->controllerSession->started) {
        // Registration succeeded, so the previous session has finished using its actors.
        owner->controllerSession = std::make_shared<ServerControllerSession>();
    }
    auto session = owner->controllerSession;
    for (const auto& [_, callback] : ctx->callbacks) {
        callback->tsfn.Unref(env);
        callback->wrap_promise = [session = std::weak_ptr(session)](maajs::PromiseType promise) {
            return session.lock()->wait_for_callback(promise);
        };
    }
    session->controllers.push_back(std::move(ctx));
}

static void add_resource_sink(maajs::FunctionType func)
{
    auto ctx = std::make_unique<maajs::CallbackContext>(func, "ResourceSink");
    MaaAgentServerAddResourceSink(ResourceSink, ctx.get());
    ExtContext::get(func.Env())->globalCallbacks.push_back(std::move(ctx));
}

static void add_controller_sink(maajs::FunctionType func)
{
    auto ctx = std::make_unique<maajs::CallbackContext>(func, "ControllerSink");
    MaaAgentServerAddControllerSink(ControllerSink, ctx.get());
    ExtContext::get(func.Env())->globalCallbacks.push_back(std::move(ctx));
}

static void add_tasker_sink(maajs::FunctionType func)
{
    auto ctx = std::make_unique<maajs::CallbackContext>(func, "TaskerSink");
    MaaAgentServerAddTaskerSink(TaskerSink, ctx.get());
    ExtContext::get(func.Env())->globalCallbacks.push_back(std::move(ctx));
}

static void add_context_sink(maajs::FunctionType func)
{
    auto ctx = std::make_unique<maajs::CallbackContext>(func, "ContextSink");
    MaaAgentServerAddContextSink(ContextSink, ctx.get());
    ExtContext::get(func.Env())->globalCallbacks.push_back(std::move(ctx));
}

static maajs::PromiseType start_up(maajs::EnvType env, std::string identifier)
{
    auto* owner = ExtContext::get(env);
    if (owner->serverStarting) {
        auto result = maajs::PromiseType::Deferred::New(env);
        result.Resolve(maajs::BooleanType::New(env, false));
        return result.Promise();
    }
    owner->serverStarting = true;
    auto work = new maajs::AsyncWork<bool>(env, [identifier]() { return MaaAgentServerStartUp(identifier.c_str()); });
    work->Queue();
    return work->Promise().Then(maajs::FunctionType::New(env, [owner](const maajs::CallbackInfo& info) {
        owner->serverStarting = false;
        if (owner->controllerSession) {
            if (info[0].ToBoolean()) {
                owner->controllerSession->started = true;
            }
            else if (!owner->controllerSession->started) {
                owner->controllerSession->stopping = false;
            }
        }
        return info[0];
    }));
}

static maajs::PromiseType wait_for_server(maajs::EnvType env, void (*operation)())
{
    auto* owner = ExtContext::get(env);
    auto session = owner->controllerSession;
    if (operation == MaaAgentServerShutDown && session && (session->started || owner->serverStarting)) {
        // An actor may await shut_down() itself. Fail its in-flight native RPC before waiting for join.
        session->cancel_callbacks(env);
    }
    auto result = maajs::PromiseType::Deferred::New(env);
    auto joined = session && session->started ? std::weak_ptr(session) : std::weak_ptr<ServerControllerSession>();
    auto finished = maajs::FunctionType::New(env, [owner, joined, result](const maajs::CallbackInfo& info) {
        if (auto current = joined.lock(); current && owner->controllerSession == current) {
            owner->controllerSession.reset();
        }
        result.Resolve(info.Env().Undefined());
    });
    // A join may last for the entire session. Keep libuv workers available for other Agent operations.
    auto notify = Napi::ThreadSafeFunction::New(env, finished, "AgentServerWait", 0, 1);
    try {
        std::thread([operation, notify]() mutable {
            operation();
            notify.BlockingCall();
            notify.Release();
        }).detach();
    }
    catch (...) {
        notify.Release();
        throw;
    }
    return result.Promise();
}

static maajs::PromiseType shut_down(maajs::EnvType env)
{
    return wait_for_server(env, MaaAgentServerShutDown);
}

static maajs::PromiseType join(maajs::EnvType env)
{
    return wait_for_server(env, MaaAgentServerJoin);
}

static void detach()
{
    MaaAgentServerDetach();
}

maajs::ValueType load_server(maajs::EnvType env)
{
    auto obj = maajs::ObjectType::New(env);
    env.AddCleanupHook([](ExtContext* owner) { owner->controllerSession.reset(); }, ExtContext::get(env));

    MAA_BIND_FUNC(obj, "register_custom_recognition", register_custom_recognition);
    MAA_BIND_FUNC(obj, "register_custom_action", register_custom_action);
    MAA_BIND_FUNC(obj, "register_custom_controller", register_custom_controller);
    MAA_BIND_FUNC(obj, "add_resource_sink", add_resource_sink);
    MAA_BIND_FUNC(obj, "add_controller_sink", add_controller_sink);
    MAA_BIND_FUNC(obj, "add_tasker_sink", add_tasker_sink);
    MAA_BIND_FUNC(obj, "add_context_sink", add_context_sink);
    MAA_BIND_FUNC(obj, "start_up", start_up);
    MAA_BIND_FUNC(obj, "shut_down", shut_down);
    MAA_BIND_FUNC(obj, "join", join);
    MAA_BIND_FUNC(obj, "detach", detach);

    return obj;
}
