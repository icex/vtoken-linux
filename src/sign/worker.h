// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>

namespace vtoken::sign {

/// One thread that runs tasks in the order in which they were posted.
class Worker
{
public:
    Worker();
    /// Runs what has been posted, then ends the thread.
    ~Worker();
    Worker(const Worker &) = delete;
    Worker &operator=(const Worker &) = delete;

    /// The future delivers what the task returns or throws.
    template <typename Task>
    auto post(Task task) -> std::future<decltype(task())>
    {
        // std::function wants something that can be copied.
        auto packaged = std::make_shared<std::packaged_task<decltype(task())()>>(std::move(task));
        auto result = packaged->get_future();
        enqueue([packaged] { (*packaged)(); });
        return result;
    }

private:
    void enqueue(std::function<void()> task);
    void run();

    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::deque<std::function<void()>> m_tasks;
    bool m_ending = false;
    std::thread m_thread; ///< last, because it uses the others from the start
};

} // namespace vtoken::sign
