#include <MaaControlUnit/MaaControlUnitAPI.h>

#include <cstddef>

constexpr auto slot_size = sizeof(MaaCustomControllerCallbacks::connect);
static_assert(offsetof(MaaCustomControllerCallbacks, connected) == slot_size);
static_assert(offsetof(MaaCustomControllerCallbacks, get_info) == 20 * slot_size);
static_assert(sizeof(MaaCustomControllerCallbacks) == 21 * slot_size);

using namespace MAA_CTRL_UNIT_NS;

class ScrollProbe final : public ScrollableUnit
{
public:
    bool scroll(int dx, int dy) override { return dx == 3 && dy == -2; }
};

int main()
{
    ScrollProbe probe;
    MaaCustomControllerCallbacks callbacks { };
    callbacks.scroll = [](int32_t dx, int32_t dy, void* arg) -> MaaBool {
        return static_cast<ScrollProbe*>(arg)->scroll(dx, dy);
    };
    auto* handle = MaaCustomControlUnitCreate(&callbacks, &probe);
    MaaControlUnitHandle base = handle;
    auto* scrollable = dynamic_cast<ScrollableUnit*>(base);
    bool ok = scrollable && dynamic_cast<CustomControlUnitAPI*>(base) == handle && scrollable->scroll(3, -2);
    MaaCustomControlUnitDestroy(handle);
    return ok ? 0 : 1;
}
