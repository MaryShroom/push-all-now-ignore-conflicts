#include "GitJobRunner.h"

#include <QMetaObject>

GitJobRunner::GitJobRunner(std::unique_ptr<GitBackend> backend, QObject *parent)
    : QObject(parent), m_backend(std::move(backend))
{
    m_worker = std::jthread([this](std::stop_token stop) { workerLoop(stop); });
}

GitJobRunner::~GitJobRunner()
{
    {
        std::lock_guard lock(m_mutex);
        for (Task &task : m_queue)
            task.stop.request_stop();
        m_queue.clear();
        m_running.request_stop();
    }
    m_worker.request_stop();
    m_worker.join();

    // Whatever finished but was never delivered is dropped here, on this thread.
    std::lock_guard lock(m_mutex);
    m_completions.clear();
}

GitJob GitJobRunner::enqueue(Task task)
{
    GitJob handle(task.stop);
    {
        std::lock_guard lock(m_mutex);
        m_queue.push_back(std::move(task));
    }
    m_wake.notify_one();
    return handle;
}

void GitJobRunner::workerLoop(std::stop_token stop)
{
    for (;;) {
        Task task;
        {
            std::unique_lock lock(m_mutex);
            if (!m_wake.wait(lock, stop, [this] { return !m_queue.empty(); }))
                return;
            task = std::move(m_queue.front());
            m_queue.pop_front();
            m_running = task.stop;
        }

        const bool cancelled = task.stop.stop_requested();
        task.run(cancelled ? nullptr : m_backend.get(), task.stop.get_token());
    }
}

void GitJobRunner::complete(std::function<void()> completion)
{
    bool needsWake = false;
    {
        std::lock_guard lock(m_mutex);
        m_completions.push_back(std::move(completion));
        needsWake = !m_drainPosted;
        m_drainPosted = true;
    }
    if (needsWake)
        QMetaObject::invokeMethod(this, "drainCompletions", Qt::QueuedConnection);
}

void GitJobRunner::drainCompletions()
{
    std::deque<std::function<void()>> batch;
    {
        std::lock_guard lock(m_mutex);
        batch.swap(m_completions);
        m_drainPosted = false;
    }
    for (auto &completion : batch)
        completion();
}
