#include "HdcProcess.h"

#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>
#include <tuple>

#include "MaaUtils/IOStream/BoostIO.hpp"
#include "MaaUtils/IOStream/ChildPipeIOStream.h"
#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

#ifdef _WIN32
namespace
{

struct AsyncReadState
{
    std::mutex mutex;
    std::condition_variable ready;
    bool done = false;
    bool failed = false;
    std::string output;
};

bool run_windows_stream(
    const std::filesystem::path& exec,
    const std::vector<std::string>& argv,
    std::chrono::milliseconds timeout,
    std::string& output)
{
    auto stream = std::make_shared<MAA_NS::ChildPipeIOStream>(exec, argv);
    auto state = std::make_shared<AsyncReadState>();
    std::thread reader([stream, state] {
        try {
            state->output = stream->read();
        }
        catch (...) {
            state->failed = true;
        }
        {
            std::lock_guard lock(state->mutex);
            state->done = true;
        }
        state->ready.notify_one();
    });

    bool completed = false;
    {
        std::unique_lock lock(state->mutex);
        completed = state->ready.wait_for(lock, timeout, [&] { return state->done; });
    }
    if (!completed) {
        try {
            // ChildPipeIOStream's Windows read is blocking. Terminating the
            // child closes the pipe and releases the reader before destruction.
            std::ignore = stream->release();
        }
        catch (...) {
            LogError << "failed to terminate timed-out hdc; detaching its reader" << VAR(exec) << VAR(argv);
            reader.detach();
            return false;
        }
        reader.join();
        LogError << "hdc read timed out" << VAR(timeout) << VAR(exec) << VAR(argv);
        return false;
    }

    reader.join();
    output = state->output;
    const bool output_complete = stream->eof();
    const bool exited_successfully = stream->release();
    return !state->failed && output_complete && exited_successfully;
}

} // namespace
#endif

HdcProcess::HdcProcess(std::filesystem::path hdc_path)
    : hdc_path_(std::move(hdc_path))
{
}

std::filesystem::path HdcProcess::executable() const
{
#if MAAUTILS_HAS_BOOST_PROCESS
    return boost::process::search_path(hdc_path_);
#else
    return hdc_path_;
#endif
}

bool HdcProcess::run(const std::vector<std::string>& argv, std::chrono::milliseconds timeout, std::string& output) const
{
    std::filesystem::path exec;
    try {
        exec = executable();
    }
    catch (const std::exception& e) {
        LogError << "failed to resolve hdc executable" << VAR(hdc_path_) << e.what();
        return false;
    }
    catch (...) {
        LogError << "failed to resolve hdc executable with unknown error" << VAR(hdc_path_);
        return false;
    }
    std::error_code error;
    if (exec.empty() || !std::filesystem::exists(exec, error) || error) {
        LogError << "hdc executable not found" << VAR(hdc_path_) << VAR(exec);
        return false;
    }

    const auto start = std::chrono::steady_clock::now();
    std::string received;
    try {
#ifdef _WIN32
        const bool succeeded = run_windows_stream(exec, argv, timeout, received);
#else
        MAA_NS::ChildPipeIOStream stream(exec, argv);
        received = stream.read(timeout);
        const bool output_complete = stream.eof();
        const bool exited_successfully = stream.release();
        const bool succeeded = output_complete && exited_successfully;
#endif
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);

        LogDebug << "hdc process finished" << VAR(exec) << VAR(argv) << VAR(timeout) << VAR(elapsed) << VAR(received.size())
                 << VAR(succeeded);
        if (!received.empty() && received.size() < 4096) {
            LogDebug << "hdc output" << received;
        }
        if (!succeeded) {
            return false;
        }
        output = std::move(received);
        return true;
    }
    catch (const std::exception& e) {
        LogError << "failed to execute hdc" << VAR(exec) << VAR(argv) << e.what();
    }
    catch (...) {
        LogError << "failed to execute hdc with unknown error" << VAR(exec) << VAR(argv);
    }
    return false;
}

MAA_CTRL_UNIT_NS_END
