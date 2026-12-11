#pragma once

#include <memory>
#include <optional>
#include <string>

#include <MaaToolkit/MaaToolkitAPI.h>

#include "buffer.h"
#include "ext.h"

struct Win32ChildSession
{
    std::shared_ptr<MaaToolkitWin32ChildSession> handle;
    std::string connection;

    static std::optional<Win32ChildSession> start()
    {
        StringBuffer connection;
        auto* session = MaaToolkitWin32ChildSessionStartProvider(connection);
        if (!session) {
            return std::nullopt;
        }
        return Win32ChildSession { { session, MaaToolkitWin32ChildSessionDestroy }, connection.str() };
    }
};

struct Win32ChildSessionImpl : public maajs::NativeClassBase
{
    Win32ChildSession session;

    constexpr static char name[] = "Win32ChildSession";

    static Win32ChildSessionImpl* ctor(const maajs::CallbackInfo&) { return new Win32ChildSessionImpl; }

    std::string get_connection() { return session.connection; }

    void destroy() { session = { }; }

    static void init_proto(maajs::ObjectType proto, maajs::FunctionType)
    {
        MAA_BIND_GETTER(proto, "connection", Win32ChildSessionImpl::get_connection);
        MAA_BIND_FUNC(proto, "destroy", Win32ChildSessionImpl::destroy);
    }
};

template <>
struct maajs::JSConvert<Win32ChildSession>
{
    static maajs::ValueType to_value(maajs::EnvType env, const Win32ChildSession& session)
    {
        auto object = maajs::CallCtorHelper(*ExtContext::get(env)->win32ChildSessionCtor);
        maajs::NativeClass<Win32ChildSessionImpl>::take(object)->session = session;
        return object;
    }
};
