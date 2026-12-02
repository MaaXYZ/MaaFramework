#include <MaaFramework/MaaAPI.h>

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string_view>

#define CHECK(expr)                            \
    do {                                       \
        if (!(expr)) {                         \
            std::cerr << #expr << " failed\n"; \
            return 1;                          \
        }                                      \
    } while (false)

static bool connect(MaaController* controller)
{
    bool use_raw_size = true;
    return MaaControllerSetOption(controller, MaaCtrlOption_ScreenshotUseRawSize, &use_raw_size, sizeof(use_raw_size))
           && MaaControllerWait(controller, MaaControllerPostConnection(controller)) == MaaStatus_Succeeded;
}

static bool check_pixel(MaaController* controller, MaaImageBuffer* image, uint8_t expected)
{
    if (MaaControllerWait(controller, MaaControllerPostScreencap(controller)) != MaaStatus_Succeeded
        || !MaaControllerCachedImage(controller, image) || MaaImageBufferWidth(image) != 2 || MaaImageBufferHeight(image) != 2
        || MaaImageBufferChannels(image) != 3) {
        return false;
    }
    auto* pixels = static_cast<uint8_t*>(MaaImageBufferGetRawData(image));
    return pixels && pixels[3] == expected; // Blue channel at (1, 0).
}

static void count_release(void* arg)
{
    ++*static_cast<int*>(arg);
}

int main(int argc, char** argv)
{
    CHECK(argc == 5);
    const char* plugin = argv[1];
    CHECK(!MaaCustomControllerCreateFromLibrary(nullptr, nullptr));
    CHECK(!MaaCustomControllerCreateFromLibrary(".", "{}"));
    CHECK(!MaaCustomControllerCreateFromLibrary("missing/controller.bin", "{}"));
    CHECK(!MaaCustomControllerCreateFromLibrary(argv[3], "{}")); // No provider exports.
    CHECK(!MaaCustomControllerCreateFromLibrary(argv[4], "{}")); // Correct ABI, missing factory.
    CHECK(!MaaCustomControllerCreateFromLibrary(plugin, "{"));
    CHECK(!MaaCustomControllerCreateFromLibrary(plugin, "[]"));
    CHECK(!MaaCustomControllerCreateFromLibrary(plugin, R"({"reject":true})"));

    const char* config = R"({"device":2})";
    auto* first = MaaCustomControllerCreateFromLibrary(plugin, nullptr);
    auto* second = MaaCustomControllerCreateFromLibrary(plugin, config);
    CHECK(first && second && first != second);
    // Same filename in another project, but with an incompatible provider ABI.
    CHECK(!MaaCustomControllerCreateFromLibrary(argv[2], "{}"));
    CHECK(connect(first));
    CHECK(connect(second));
    auto* uuid = MaaStringBufferCreate();
    CHECK(MaaControllerGetUuid(first, uuid) && std::string_view(MaaStringBufferGet(uuid)) == "{}");
    CHECK(MaaControllerGetUuid(second, uuid) && std::string_view(MaaStringBufferGet(uuid)) == config);
    MaaStringBufferDestroy(uuid);

    auto* image = MaaImageBufferCreate();
    CHECK(check_pixel(first, image, 0));
    CHECK(MaaControllerWait(first, MaaControllerPostClick(first, 1, 0)) == MaaStatus_Succeeded);
    CHECK(check_pixel(first, image, 255));
    MaaControllerDestroy(first);
    CHECK(check_pixel(second, image, 0));
    MaaControllerDestroy(second);
    MaaImageBufferDestroy(image);

    int releases = 0;
    MaaCustomControllerCallbacks callbacks {};
    callbacks.connect = [](void*) -> MaaBool {
        return true;
    };
    callbacks.connected = [](void*) -> MaaBool {
        return false;
    };
    CHECK(!MaaCustomControllerCreateWithRelease(&callbacks, 0, &releases, count_release));
    CHECK(!MaaCustomControllerCreateWithRelease(&callbacks, sizeof(callbacks.connect) - 1, &releases, count_release));
    CHECK(releases == 0);
    // Simulate a plugin built with a shorter table. The omitted connected callback defaults to true.
    auto* inner =
        MaaCustomControllerCreateWithRelease(&callbacks, offsetof(MaaCustomControllerCallbacks, connected), &releases, count_release);
    CHECK(inner);
    callbacks.connect = nullptr;
    CHECK(connect(inner));
    CHECK(MaaControllerConnected(inner));
    auto* wrapper = MaaRecordControllerCreate(inner, "./custom-controller.jsonl");
    CHECK(wrapper);
    MaaControllerDestroy(inner);
    CHECK(releases == 0);
    CHECK(connect(wrapper));
    MaaControllerDestroy(wrapper);
    CHECK(releases == 1);

    struct ExtendedCallbacks
    {
        MaaCustomControllerCallbacks v1;
        void (*new_operation)(void*);
    } extended {};
    auto* newer = MaaCustomControllerCreateWithRelease(&extended.v1, sizeof(extended), &releases, count_release);
    CHECK(newer);
    MaaControllerDestroy(newer);
    CHECK(releases == 2);
    return 0;
}
