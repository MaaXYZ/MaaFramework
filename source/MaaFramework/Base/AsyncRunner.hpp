#pragma once

#include <condition_variable>
#include <functional>
#include <list>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <thread>

#include "Common/Conf.h"
#include "MaaFramework/MaaDef.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/NonCopyable.hpp"

MAA_NS_BEGIN

template <typename Item>
class AsyncRunner : public NonCopyable
{
public:
    using Id = int64_t;
    using ProcessFunc = std::function<MaaStatusEnum(Id id, Item item)>;

public:
    explicit AsyncRunner(ProcessFunc proc);
    virtual ~AsyncRunner();
    void release();

    Id post(Item item, bool block = false);
    void wait(Id id) const;
    void wait_all() const;
    MaaStatusEnum status(Id id) const;
    std::optional<Item> get(Id id) const;
    std::optional<Item> get_running() const;

    void clear();
    bool forget_completed(Id id);
    bool on_worker_thread() const { return std::this_thread::get_id() == thread_.get_id(); }
    bool running() const;
    bool pending() const;

private:
    void working();

    ProcessFunc process_;

    std::list<std::pair<Id, Item>> queue_;
    mutable std::mutex queue_mutex_;
    std::condition_variable queue_cond_;
    std::atomic_bool running_ = false;

    Id running_id_ = 0;
    Item running_item_ { };

    mutable std::shared_mutex status_mutex_;
    std::map<Id, MaaStatusEnum> status_map_;

    Id compl_id_ = 0;
    mutable std::mutex compl_mutex_;
    mutable std::condition_variable compl_cond_;

    std::atomic_bool exit_ = false;
    inline static std::atomic<Id> cross_inst_id_ = kRunnerIdBase;

    std::thread thread_;
};

template <typename Item>
inline AsyncRunner<Item>::AsyncRunner(ProcessFunc proc)
    : process_(proc)
{
    // LogFunc;

    thread_ = std::thread(&AsyncRunner<Item>::working, this);
}

template <typename Item>
inline AsyncRunner<Item>::~AsyncRunner()
{
    LogFunc;

    release();
}

template <typename Item>
inline void AsyncRunner<Item>::release()
{
    LogFunc;

    exit_ = true;

    {
        std::unique_lock queue_lock(queue_mutex_);
        queue_cond_.notify_all();
    }

    {
        std::unique_lock compl_lock(compl_mutex_);
        compl_cond_.notify_all();
    }

    if (thread_.joinable()) {
        thread_.join();
    }
}

template <typename Item>
inline void AsyncRunner<Item>::working()
{
    // LogFunc;

    while (!exit_) {
        std::unique_lock queue_lock(queue_mutex_);
        if (exit_) {
            running_ = false;
            return;
        }

        if (queue_.empty()) {
            running_ = false;
            compl_cond_.notify_all();
            queue_cond_.wait(queue_lock);
            continue;
        }

        running_ = true;

        auto [id, item] = std::move(queue_.front());
        queue_.pop_front();

        running_id_ = id;
        running_item_ = item;
        queue_lock.unlock();

        std::unique_lock status_lock(status_mutex_);
        status_map_[id] = MaaStatus_Running;
        status_lock.unlock();

        const auto result = process_(id, std::move(item));

        {
            std::unique_lock clear_lock(queue_mutex_);
            running_id_ = 0;
            running_item_ = { };
            // Publish the busy state before completion can wake waiters.
            running_ = !queue_.empty();
        }

        status_lock.lock();
        status_map_[id] = result;
        status_lock.unlock();

        std::unique_lock compl_lock(compl_mutex_);
        compl_id_ = id;
        compl_cond_.notify_all();
    }
}

template <typename Item>
inline typename AsyncRunner<Item>::Id AsyncRunner<Item>::post(Item item, bool block)
{
    // LogFunc;

    Id id = 0;
    {
        std::unique_lock queue_lock(queue_mutex_);
        id = ++cross_inst_id_;
        queue_.emplace_back(id, std::move(item));

        {
            std::unique_lock status_lock(status_mutex_);
            status_map_.emplace(id, MaaStatus_Pending);
        }

        running_ = true;
        queue_cond_.notify_one();
    }

    if (block) {
        wait(id);
    }

    return id;
}

template <typename Item>
inline void AsyncRunner<Item>::wait(Id id) const
{
    // LogFunc << VAR(id);

    while (!exit_) {
        std::unique_lock compl_lock(compl_mutex_);
        if (exit_) {
            return;
        }

        if (id <= compl_id_) {
            return;
        }

        compl_cond_.wait(compl_lock);
    }
}

template <typename Item>
inline void AsyncRunner<Item>::wait_all() const
{
    LogFunc;

    while (!exit_) {
        std::unique_lock compl_lock(compl_mutex_);
        if (!running_ || exit_) {
            return;
        }

        compl_cond_.wait(compl_lock);
    }
}

template <typename Item>
inline MaaStatusEnum AsyncRunner<Item>::status(Id id) const
{
    std::shared_lock status_lock(status_mutex_);

    auto iter = status_map_.find(id);
    if (iter == status_map_.end()) {
        return MaaStatus_Invalid;
    }
    return iter->second;
}

template <typename Item>
inline std::optional<Item> AsyncRunner<Item>::get(Id id) const
{
    std::unique_lock queue_lock(queue_mutex_);

    if (running_id_ == id) {
        return running_item_;
    }

    for (const auto& [item_id, item] : queue_) {
        if (item_id == id) {
            return item;
        }
    }

    return std::nullopt;
}

template <typename Item>
inline std::optional<Item> AsyncRunner<Item>::get_running() const
{
    std::unique_lock queue_lock(queue_mutex_);

    if (running_id_ != 0) {
        return running_item_;
    }

    return std::nullopt;
}

template <typename Item>
inline void AsyncRunner<Item>::clear()
{
    // LogFunc;

    {
        std::unique_lock queue_lock(queue_mutex_);
        queue_ = { };
        queue_cond_.notify_all();
    }

    {
        std::unique_lock compl_lock(compl_mutex_);
        compl_id_ = cross_inst_id_;
        compl_cond_.notify_all();
    }

    {
        std::unique_lock status_lock(status_mutex_);
        status_map_.clear();
    }
}

template <typename Item>
inline bool AsyncRunner<Item>::forget_completed(Id id)
{
    std::unique_lock lock(status_mutex_);
    auto iter = status_map_.find(id);
    if (iter == status_map_.end()) {
        return true;
    }
    if (iter->second == MaaStatus_Pending || iter->second == MaaStatus_Running) {
        return false;
    }
    status_map_.erase(iter);
    return true;
}

template <typename Item>
inline bool AsyncRunner<Item>::running() const
{
    return running_;
}

template <typename Item>
inline bool AsyncRunner<Item>::pending() const
{
    std::unique_lock queue_lock(queue_mutex_);
    return !queue_.empty();
}

MAA_NS_END
