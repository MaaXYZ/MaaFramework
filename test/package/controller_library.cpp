#include <MaaFramework/MaaAPI.h>
#include <MaaPlugin/MaaCustomControllerPlugin.h>
#include <MaaUtils/LibraryHolder.h>
#include <meojson/json.hpp>

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string_view>
#include <type_traits>

#define CHECK(expr)                            \
    do {                                       \
        if (!(expr)) {                         \
            std::cerr << #expr << " failed\n"; \
            return 1;                          \
        }                                      \
    } while (false)

using Module = MAA_NS::LibraryHolder<void>::Module;
static_assert(!std::is_copy_assignable_v<Module> && !std::is_move_assignable_v<Module>);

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

static int release_count(MaaController* observer, MaaStringBuffer* text)
{
    if (!MaaControllerGetInfo(observer, text)) {
        return -1;
    }
    auto info = json::parse(MaaStringBufferGet(text));
    return info ? info->get("release_count", -1) : -1;
}

int main(int argc, char** argv)
{
    CHECK(argc >= 7);
    const char* plugin = argv[1];
#ifndef _WIN32
    {
        const auto path = std::filesystem::current_path() / "unlinked-controller-plugin";
        std::filesystem::copy_file(plugin, path, std::filesystem::copy_options::overwrite_existing);
        const Module first(path);
        const auto renamed = path.parent_path() / "renamed-controller-plugin";
        std::filesystem::rename(path, renamed);
        const Module second(renamed);
        CHECK(std::filesystem::remove(renamed));
        for (const Module* module : { &first, &second }) {
            CHECK(*module);
            auto* version = module->get_function<decltype(GetApiVersion)>("GetApiVersion");
            CHECK(version && version() == MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION);
        }
    }
#endif
    CHECK(!MaaCustomControllerCreateFromLibrary(nullptr, nullptr));
    CHECK(!MaaCustomControllerCreateFromLibrary(".", "{}"));
    CHECK(!MaaCustomControllerCreateFromLibrary("missing/controller.bin", "{}"));
    for (int i = 4; i < argc; ++i) {
        CHECK(!MaaCustomControllerCreateFromLibrary(argv[i], "{}"));
    }
    CHECK(!MaaCustomControllerCreateFromLibrary(plugin, "{"));
    CHECK(!MaaCustomControllerCreateFromLibrary(plugin, "[]"));
    CHECK(!MaaCustomControllerCreateFromLibrary(plugin, R"({"reject":true})"));

    const char* config = R"({"device":2})";
    auto* first = MaaCustomControllerCreateFromLibrary(plugin, nullptr);
    auto* second = MaaCustomControllerCreateFromLibrary(plugin, config);
    CHECK(first && second && first != second);
    // All three libraries have the same filename in different project directories.
    auto* other = MaaCustomControllerCreateFromLibrary(argv[2], nullptr);
    CHECK(other && connect(other));
    CHECK(!MaaCustomControllerCreateFromLibrary(argv[3], "{}"));
    CHECK(connect(first));
    CHECK(connect(second));
    auto* text = MaaStringBufferCreate();
    CHECK(MaaControllerGetUuid(first, text) && std::string_view(MaaStringBufferGet(text)) == "{}");
    CHECK(MaaControllerGetUuid(second, text) && std::string_view(MaaStringBufferGet(text)) == config);
    CHECK(release_count(second, text) == 0);

    auto* image = MaaImageBufferCreate();
    CHECK(check_pixel(first, image, 0));
    CHECK(MaaControllerWait(first, MaaControllerPostClick(first, 1, 0)) == MaaStatus_Succeeded);
    CHECK(check_pixel(first, image, 255));
    MaaControllerDestroy(first);
    CHECK(check_pixel(second, image, 0));
    MaaImageBufferDestroy(image);

    int expected_releases = 1;
    CHECK(release_count(second, text) == expected_releases);
    CHECK(release_count(other, text) == 0);
    auto* other_recording = MaaRecordControllerCreate(other, "./other-controller.jsonl");
    CHECK(other_recording);
    MaaControllerDestroy(other);
    CHECK(connect(other_recording)); // The recording now holds the only reference to this library.
    MaaControllerDestroy(other_recording);
    CHECK(release_count(second, text) == expected_releases);
    for (const char* invalid : { R"({"table":"null"})", R"({"table":"empty"})", R"({"table":"partial-pointer"})" }) {
        CHECK(!MaaCustomControllerCreateFromLibrary(plugin, invalid));
        CHECK(release_count(second, text) == ++expected_releases);
    }

    auto* inner = MaaCustomControllerCreateFromLibrary(plugin, R"({"table":"short"})");
    CHECK(inner);
    CHECK(connect(inner));
    CHECK(MaaControllerConnected(inner)); // The omitted connected callback defaults to true.
    auto* wrapper = MaaRecordControllerCreate(inner, "./custom-controller.jsonl");
    CHECK(wrapper);
    MaaControllerDestroy(inner);
    CHECK(release_count(second, text) == expected_releases);
    CHECK(connect(wrapper));
    MaaControllerDestroy(wrapper);
    CHECK(release_count(second, text) == ++expected_releases);

    auto* newer = MaaCustomControllerCreateFromLibrary(plugin, R"({"table":"long"})");
    CHECK(newer);
    MaaControllerDestroy(newer);
    CHECK(release_count(second, text) == ++expected_releases);

    auto* throwing = MaaCustomControllerCreateFromLibrary(plugin, R"({"release":"throw"})");
    CHECK(throwing);
    MaaControllerDestroy(throwing);
    CHECK(release_count(second, text) == ++expected_releases);
    MaaStringBufferDestroy(text);
    MaaControllerDestroy(second);
    return 0;
}
