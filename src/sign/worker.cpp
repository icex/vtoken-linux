// SPDX-License-Identifier: GPL-3.0-or-later
#include "worker.h"

namespace vtoken::sign {

Worker::Worker() : m_thread(&Worker::run, this) {}

Worker::~Worker()
{
    {
        const std::lock_guard lock(m_mutex);
        m_ending = true;
    }
    m_changed.notify_one();
    m_thread.join();
}

void Worker::enqueue(std::function<void()> task)
{
    {
        const std::lock_guard lock(m_mutex);
        m_tasks.push_back(std::move(task));
    }
    m_changed.notify_one();
}

void Worker::run()
{
    std::unique_lock lock(m_mutex);
    while (true) {
        m_changed.wait(lock, [this] { return m_ending || !m_tasks.empty(); });
        if (m_tasks.empty())
            return;
        {
            const auto task = std::move(m_tasks.front());
            m_tasks.pop_front();
            lock.unlock();
            task();
            // The task, and what it holds on to, goes away before the lock is
            // taken again.
        }
        lock.lock();
    }
}

} // namespace vtoken::sign
