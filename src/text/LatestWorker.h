#pragma once

#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

// Runs a function on a thread of its own for the newest input only.
//
// submit() can be called as fast as you like: work that has not started yet is
// replaced, so a burst of edits costs one computation. The thread sleeps on a
// condition variable when there is nothing to do, so an idle program uses no
// CPU. When a result is ready `notify` is called on the worker's thread; it must
// be cheap and thread-safe (post an event), and the result is fetched with take().
//
// The destructor waits for the computation that is running, so keep `work` short
// or make it quick to finish.
template<class In, class Out>
class LatestWorker
{
public:
    using Work = std::function<Out(const In &)>;

    LatestWorker(Work work, std::function<void()> notify)
        : m_work(std::move(work)), m_notify(std::move(notify)), m_thread([this] { run(); })
    {
    }

    ~LatestWorker()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
        }
        m_wake.notify_one();
        m_thread.join();
    }

    LatestWorker(const LatestWorker &) = delete;
    LatestWorker &operator=(const LatestWorker &) = delete;

    void submit(In input)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_input = std::move(input);
        }
        m_wake.notify_one();
    }

    // The newest finished result that has not been taken, if any.
    std::optional<Out> take()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::optional<Out> result = std::move(m_output);
        m_output.reset();
        return result;
    }

private:
    void run()
    {
        for (;;) {
            In input;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_wake.wait(lock, [this] { return m_input.has_value() || m_stop; });
                if (m_stop)
                    return;
                input = std::move(*m_input);
                m_input.reset();
            }
            Out output = m_work(input);
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_output = std::move(output);
            }
            if (m_notify)
                m_notify();
        }
    }

    Work m_work;
    std::function<void()> m_notify;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::optional<In> m_input;
    std::optional<Out> m_output;
    bool m_stop = false;
    std::thread m_thread; // last: everything above exists before it starts
};
