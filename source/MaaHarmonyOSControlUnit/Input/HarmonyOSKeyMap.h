#pragma once

#include <unordered_map>

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

// Generated from the 2026-10-11 snapshots of OpenHarmony interface_sdk-js keyCode.d.ts
// (sha256 prefix 2d4f50624cd6e95f) and AOSP KeyEvent.java (eb4b0f7b2de423f5).
// The table has 184 same-name entries and 2 reviewed semantic pairs. Unknown keys fail closed.
inline int android_to_harmonyos_keycode(int android_keycode)
{
    static const std::unordered_map<int, int> kKeycodeMap = {
        { 3, 1 },      // KEYCODE_HOME
        { 4, 2 },      // KEYCODE_BACK
        { 7, 2000 },   // KEYCODE_0
        { 8, 2001 },   // KEYCODE_1
        { 9, 2002 },   // KEYCODE_2
        { 10, 2003 },  // KEYCODE_3
        { 11, 2004 },  // KEYCODE_4
        { 12, 2005 },  // KEYCODE_5
        { 13, 2006 },  // KEYCODE_6
        { 14, 2007 },  // KEYCODE_7
        { 15, 2008 },  // KEYCODE_8
        { 16, 2009 },  // KEYCODE_9
        { 17, 2010 },  // KEYCODE_STAR
        { 18, 2011 },  // KEYCODE_POUND
        { 19, 2012 },  // KEYCODE_DPAD_UP
        { 20, 2013 },  // KEYCODE_DPAD_DOWN
        { 21, 2014 },  // KEYCODE_DPAD_LEFT
        { 22, 2015 },  // KEYCODE_DPAD_RIGHT
        { 23, 2016 },  // KEYCODE_DPAD_CENTER
        { 24, 16 },    // KEYCODE_VOLUME_UP
        { 25, 17 },    // KEYCODE_VOLUME_DOWN
        { 26, 18 },    // KEYCODE_POWER
        { 27, 19 },    // KEYCODE_CAMERA
        { 29, 2017 },  // KEYCODE_A
        { 30, 2018 },  // KEYCODE_B
        { 31, 2019 },  // KEYCODE_C
        { 32, 2020 },  // KEYCODE_D
        { 33, 2021 },  // KEYCODE_E
        { 34, 2022 },  // KEYCODE_F
        { 35, 2023 },  // KEYCODE_G
        { 36, 2024 },  // KEYCODE_H
        { 37, 2025 },  // KEYCODE_I
        { 38, 2026 },  // KEYCODE_J
        { 39, 2027 },  // KEYCODE_K
        { 40, 2028 },  // KEYCODE_L
        { 41, 2029 },  // KEYCODE_M
        { 42, 2030 },  // KEYCODE_N
        { 43, 2031 },  // KEYCODE_O
        { 44, 2032 },  // KEYCODE_P
        { 45, 2033 },  // KEYCODE_Q
        { 46, 2034 },  // KEYCODE_R
        { 47, 2035 },  // KEYCODE_S
        { 48, 2036 },  // KEYCODE_T
        { 49, 2037 },  // KEYCODE_U
        { 50, 2038 },  // KEYCODE_V
        { 51, 2039 },  // KEYCODE_W
        { 52, 2040 },  // KEYCODE_X
        { 53, 2041 },  // KEYCODE_Y
        { 54, 2042 },  // KEYCODE_Z
        { 55, 2043 },  // KEYCODE_COMMA
        { 56, 2044 },  // KEYCODE_PERIOD
        { 57, 2045 },  // KEYCODE_ALT_LEFT
        { 58, 2046 },  // KEYCODE_ALT_RIGHT
        { 59, 2047 },  // KEYCODE_SHIFT_LEFT
        { 60, 2048 },  // KEYCODE_SHIFT_RIGHT
        { 61, 2049 },  // KEYCODE_TAB
        { 62, 2050 },  // KEYCODE_SPACE
        { 63, 2051 },  // KEYCODE_SYM
        { 64, 2052 },  // KEYCODE_EXPLORER
        { 65, 2053 },  // KEYCODE_ENVELOPE
        { 66, 2054 },  // KEYCODE_ENTER
        { 67, 2055 },  // KEYCODE_DEL
        { 68, 2056 },  // KEYCODE_GRAVE
        { 69, 2057 },  // KEYCODE_MINUS
        { 70, 2058 },  // KEYCODE_EQUALS
        { 71, 2059 },  // KEYCODE_LEFT_BRACKET
        { 72, 2060 },  // KEYCODE_RIGHT_BRACKET
        { 73, 2061 },  // KEYCODE_BACKSLASH
        { 74, 2062 },  // KEYCODE_SEMICOLON
        { 75, 2063 },  // KEYCODE_APOSTROPHE
        { 76, 2064 },  // KEYCODE_SLASH
        { 77, 2065 },  // KEYCODE_AT
        { 81, 2066 },  // KEYCODE_PLUS
        { 82, 2067 },  // KEYCODE_MENU
        { 84, 9 },     // KEYCODE_SEARCH
        { 85, 10 },    // KEYCODE_MEDIA_PLAY_PAUSE
        { 86, 11 },    // KEYCODE_MEDIA_STOP
        { 87, 12 },    // KEYCODE_MEDIA_NEXT
        { 88, 13 },    // KEYCODE_MEDIA_PREVIOUS
        { 89, 14 },    // KEYCODE_MEDIA_REWIND
        { 90, 15 },    // KEYCODE_MEDIA_FAST_FORWARD
        { 91, 23 },    // KEYCODE_MUTE
        { 92, 2068 },  // KEYCODE_PAGE_UP
        { 93, 2069 },  // KEYCODE_PAGE_DOWN
        { 96, 2301 },  // KEYCODE_BUTTON_A
        { 97, 2302 },  // KEYCODE_BUTTON_B
        { 99, 2304 },  // KEYCODE_BUTTON_X
        { 100, 2305 }, // KEYCODE_BUTTON_Y
        { 102, 2307 }, // KEYCODE_BUTTON_L1
        { 103, 2308 }, // KEYCODE_BUTTON_R1
        { 104, 2309 }, // KEYCODE_BUTTON_L2
        { 105, 2310 }, // KEYCODE_BUTTON_R2
        { 106, 2314 }, // KEYCODE_BUTTON_THUMBL
        { 107, 2315 }, // KEYCODE_BUTTON_THUMBR
        { 108, 2312 }, // KEYCODE_BUTTON_START
        { 109, 2311 }, // KEYCODE_BUTTON_SELECT
        { 110, 2313 }, // KEYCODE_BUTTON_MODE
        { 111, 2070 }, // KEYCODE_ESCAPE
        { 112, 2071 }, // KEYCODE_FORWARD_DEL
        { 113, 2072 }, // KEYCODE_CTRL_LEFT
        { 114, 2073 }, // KEYCODE_CTRL_RIGHT
        { 115, 2074 }, // KEYCODE_CAPS_LOCK
        { 116, 2075 }, // KEYCODE_SCROLL_LOCK
        { 117, 2076 }, // KEYCODE_META_LEFT
        { 118, 2077 }, // KEYCODE_META_RIGHT
        { 119, 2078 }, // KEYCODE_FUNCTION
        { 120, 2079 }, // KEYCODE_SYSRQ
        { 121, 2080 }, // KEYCODE_BREAK
        { 122, 2081 }, // KEYCODE_MOVE_HOME
        { 123, 2082 }, // KEYCODE_MOVE_END
        { 124, 2083 }, // KEYCODE_INSERT
        { 125, 2084 }, // KEYCODE_FORWARD
        { 126, 2085 }, // KEYCODE_MEDIA_PLAY
        { 127, 2086 }, // KEYCODE_MEDIA_PAUSE
        { 128, 2087 }, // KEYCODE_MEDIA_CLOSE
        { 129, 2088 }, // KEYCODE_MEDIA_EJECT
        { 130, 2089 }, // KEYCODE_MEDIA_RECORD
        { 131, 2090 }, // KEYCODE_F1
        { 132, 2091 }, // KEYCODE_F2
        { 133, 2092 }, // KEYCODE_F3
        { 134, 2093 }, // KEYCODE_F4
        { 135, 2094 }, // KEYCODE_F5
        { 136, 2095 }, // KEYCODE_F6
        { 137, 2096 }, // KEYCODE_F7
        { 138, 2097 }, // KEYCODE_F8
        { 139, 2098 }, // KEYCODE_F9
        { 140, 2099 }, // KEYCODE_F10
        { 141, 2100 }, // KEYCODE_F11
        { 142, 2101 }, // KEYCODE_F12
        { 143, 2102 }, // KEYCODE_NUM_LOCK
        { 144, 2103 }, // KEYCODE_NUMPAD_0
        { 145, 2104 }, // KEYCODE_NUMPAD_1
        { 146, 2105 }, // KEYCODE_NUMPAD_2
        { 147, 2106 }, // KEYCODE_NUMPAD_3
        { 148, 2107 }, // KEYCODE_NUMPAD_4
        { 149, 2108 }, // KEYCODE_NUMPAD_5
        { 150, 2109 }, // KEYCODE_NUMPAD_6
        { 151, 2110 }, // KEYCODE_NUMPAD_7
        { 152, 2111 }, // KEYCODE_NUMPAD_8
        { 153, 2112 }, // KEYCODE_NUMPAD_9
        { 154, 2113 }, // KEYCODE_NUMPAD_DIVIDE
        { 155, 2114 }, // KEYCODE_NUMPAD_MULTIPLY
        { 156, 2115 }, // KEYCODE_NUMPAD_SUBTRACT
        { 157, 2116 }, // KEYCODE_NUMPAD_ADD
        { 158, 2117 }, // KEYCODE_NUMPAD_DOT
        { 159, 2118 }, // KEYCODE_NUMPAD_COMMA
        { 160, 2119 }, // KEYCODE_NUMPAD_ENTER
        { 161, 2120 }, // KEYCODE_NUMPAD_EQUALS
        { 162, 2121 }, // KEYCODE_NUMPAD_LEFT_PAREN
        { 163, 2122 }, // KEYCODE_NUMPAD_RIGHT_PAREN
        { 164, 22 },   // KEYCODE_VOLUME_MUTE
        { 165, 2664 }, // KEYCODE_INFO
        { 170, 2672 }, // KEYCODE_TV
        { 187, 2717 }, // KEYCODE_APP_SWITCH -> KEYCODE_TASKMANAGER
        { 208, 2685 }, // KEYCODE_CALENDAR
        { 211, 2601 }, // KEYCODE_ZENKAKU_HANKAKU
        { 213, 2608 }, // KEYCODE_MUHENKAN
        { 214, 2606 }, // KEYCODE_HENKAN
        { 215, 2607 }, // KEYCODE_KATAKANA_HIRAGANA
        { 216, 2615 }, // KEYCODE_YEN
        { 217, 2603 }, // KEYCODE_RO
        { 219, 2722 }, // KEYCODE_ASSIST -> KEYCODE_ASSISTANT
        { 220, 41 },   // KEYCODE_BRIGHTNESS_DOWN
        { 221, 40 },   // KEYCODE_BRIGHTNESS_UP
        { 223, 2600 }, // KEYCODE_SLEEP
        { 224, 2802 }, // KEYCODE_WAKEUP
        { 259, 2625 }, // KEYCODE_HELP
        { 277, 2624 }, // KEYCODE_CUT
        { 278, 2620 }, // KEYCODE_COPY
        { 279, 2622 }, // KEYCODE_PASTE
        { 285, 2635 }, // KEYCODE_REFRESH
        { 320, 2640 }, // KEYCODE_NEW
        { 321, 2642 }, // KEYCODE_CLOSE
        { 323, 2645 }, // KEYCODE_PRINT
        { 326, 2816 }, // KEYCODE_F13
        { 327, 2817 }, // KEYCODE_F14
        { 328, 2818 }, // KEYCODE_F15
        { 329, 2819 }, // KEYCODE_F16
        { 330, 2820 }, // KEYCODE_F17
        { 331, 2821 }, // KEYCODE_F18
        { 332, 2822 }, // KEYCODE_F19
        { 333, 2823 }, // KEYCODE_F20
        { 334, 2824 }, // KEYCODE_F21
        { 335, 2825 }, // KEYCODE_F22
        { 336, 2826 }, // KEYCODE_F23
        { 337, 2827 }, // KEYCODE_F24
    };

    const auto iter = kKeycodeMap.find(android_keycode);
    return iter == kKeycodeMap.end() ? -1 : iter->second;
}

MAA_CTRL_UNIT_NS_END
