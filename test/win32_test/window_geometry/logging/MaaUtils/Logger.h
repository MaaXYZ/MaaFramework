#pragma once

// Compile the real Win32 helpers without the logging runtime.
namespace WindowGeometryTest
{
struct NullLog
{
    template <typename T>
    const NullLog& operator<<(const T&) const
    {
        return *this;
    }
};
}

#define LogInfo                   \
    ::WindowGeometryTest::NullLog \
    {                             \
    }
#define LogDebug                  \
    ::WindowGeometryTest::NullLog \
    {                             \
    }
#define VAR(value) (value)
#define LogWarn LogInfo
#define LogError LogInfo
#define LogFunc ((void)0)
#define VAR_VOIDP(value) VAR(value)
