#include <atomic>
#include <barrier>
#include <cctype>
#include <iostream>
#include <string_view>
#include <thread>
#include <vector>

#include "MaaFramework/MaaAPI.h"

namespace
{
struct State
{
    std::atomic<int> failures { 0 };
    std::atomic<int> callbacks { 0 };
};

bool check_hash(const MaaResource* resource, MaaStringBuffer* buffer, bool allow_empty)
{
    if (!MaaResourceGetHash(resource, buffer)) {
        return allow_empty;
    }
    const char* value = MaaStringBufferGet(buffer);
    if (!value) {
        return false;
    }
    const std::string_view hash(value);
    if (hash.empty()) {
        return allow_empty;
    }
    if (hash.size() > 2 * sizeof(size_t)) {
        return false;
    }
    for (unsigned char ch : hash) {
        if (!std::isxdigit(ch)) {
            return false;
        }
    }
    return true;
}

void MAA_CALL on_resource(void* handle, const char*, const char*, void* opaque)
{
    auto& state = *static_cast<State*>(opaque);
    MaaStringBuffer* buffer = MaaStringBufferCreate();
    if (!buffer || !check_hash(static_cast<MaaResource*>(handle), buffer, true)) {
        state.failures.fetch_add(1, std::memory_order_relaxed);
    }
    if (buffer) {
        MaaStringBufferDestroy(buffer);
    }
    state.callbacks.fetch_add(1, std::memory_order_relaxed);
}
} // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::cerr << "Usage: resource_hash_concurrency_test <empty-image-dir>\n";
        return 2;
    }
    MaaLoggingLevel level = MaaLoggingLevel_Off;
    if (!MaaGlobalSetOption(MaaGlobalOption_StdoutLevel, &level, sizeof(level))) {
        return 3;
    }
    MaaResource* resource = MaaResourceCreate();
    if (!resource) {
        return 4;
    }
    MaaInferenceExecutionProvider provider = MaaInferenceExecutionProvider_CPU;
    if (!MaaResourceSetOption(resource, MaaResOption_InferenceExecutionProvider, &provider, sizeof(provider))) {
        MaaResourceDestroy(resource);
        return 5;
    }
    State state;
    const MaaSinkId sink = MaaResourceAddSink(resource, on_resource, &state);
    if (sink == MaaInvalidId) {
        MaaResourceDestroy(resource);
        return 5;
    }
    constexpr int kReaders = 4;
    constexpr int kRounds = 100;
    std::barrier start(kReaders + 1);
    std::atomic<bool> stop { false };
    std::atomic<int> reads { 0 };
    std::vector<std::thread> readers;
    for (int i = 0; i < kReaders; ++i) {
        readers.emplace_back([&] {
            MaaStringBuffer* buffer = MaaStringBufferCreate();
            if (!buffer) {
                state.failures.fetch_add(1, std::memory_order_relaxed);
                start.arrive_and_wait();
                return;
            }
            start.arrive_and_wait();
            while (!stop.load(std::memory_order_relaxed)) {
                if (!check_hash(resource, buffer, true)) {
                    state.failures.fetch_add(1, std::memory_order_relaxed);
                }
                reads.fetch_add(1, std::memory_order_relaxed);
                std::this_thread::yield();
            }
            MaaStringBufferDestroy(buffer);
        });
    }
    MaaStringBuffer* final_hash = MaaStringBufferCreate();
    int completed = 0;
    start.arrive_and_wait();
    if (!final_hash) {
        state.failures.fetch_add(1, std::memory_order_relaxed);
    }
    for (int round = 0; final_hash && round < kRounds; ++round) {
        const MaaResId id = MaaResourcePostImage(resource, argv[1]);
        if (id == MaaInvalidId || MaaResourceWait(resource, id) != MaaStatus_Succeeded || !check_hash(resource, final_hash, false)
            || !MaaResourceClear(resource) || MaaResourceGetHash(resource, final_hash)) {
            state.failures.fetch_add(1, std::memory_order_relaxed);
            break;
        }
        ++completed;
    }
    stop.store(true, std::memory_order_relaxed);
    for (auto& reader : readers) {
        reader.join();
    }
    if (final_hash) {
        MaaStringBufferDestroy(final_hash);
    }
    MaaResourceRemoveSink(resource, sink);
    MaaResourceDestroy(resource);
    const int errors = state.failures.load(std::memory_order_relaxed);
    const int read_count = reads.load(std::memory_order_relaxed);
    const int callback_count = state.callbacks.load(std::memory_order_relaxed);
    std::cout << "rounds=" << completed << " reads=" << read_count << " callbacks=" << callback_count << " failures=" << errors << '\n';
    return completed == kRounds && read_count > 0 && callback_count >= 2 * kRounds && errors == 0 ? 0 : 1;
}
