#pragma once

#include <iostream>

inline int harmonyos_test_failures = 0;

inline void harmonyos_check(bool condition, const char* expression, int line)
{
    if (condition) {
        return;
    }
    std::cerr << "line " << line << ": check failed: " << expression << '\n';
    ++harmonyos_test_failures;
}

#define HARMONYOS_CHECK(expression) harmonyos_check(static_cast<bool>(expression), #expression, __LINE__)
