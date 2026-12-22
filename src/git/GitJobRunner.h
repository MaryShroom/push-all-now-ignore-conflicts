#pragma once

#include "GitBackend.h"

#include <QObject>
#include <QPointer>

#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <type_traits>
#include <utility>

// Handle to a submitted job. Copyable. Cancelling a finished job does nothing.
class GitJob
{
public:
    GitJob() = default;
    explicit GitJob(std::stop_source stop) : m_stop(std::move(stop)) {}

    void cancel() const { m_stop.request_stop(); }

private:
    std::stop_source m_stop{std::nostopstate};
};

// Runs GitBackend calls on one worker thread and hands each result back on
// the runner's own thread (the UI thread, if the runner was created there).
//
// - Jobs run one at a time, in submission order, so the backend is never used
//   from two threads at once.
// - The worker sleeps on a condition variable. There are no timers or polling.
// - Every submitted job gets its `done` callback exactly once, with either its
//   result or a Cancelled error. A job cancelled before it starts is skipped
//   and reports Cancelled once the worker reaches it, which is after any job
//   ahead of it. Cancelling a running job asks the backend to stop through
//   the token.
// - `done` is called, and destroyed, on the runner's thread, so it may capture
//   things that belong to that thread. `work` runs and is destroyed on the
//   worker. Both must be copyable.
// - If `context` is destroyed before the result arrives, `done` is not called.
//   Pass the object that `done` touches.
// - Destroying the runner cancels the running job, drops queued jobs, and
//   waits for the worker to finish. No callbacks arrive after that.
// - submit() may be called from any thread.
class GitJobRunner : public QObject
{
    Q_OBJECT

public:
    explicit GitJobRunner(std::unique_ptr<GitBackend> backend, QObject *parent = nullptr);
    ~GitJobRunner() override;

    // work: GitResult<T>(GitBackend &, std::stop_token), runs on the worker.
    // done: void(GitResult<T>), runs on the runner's thread.
    template <class Work, class Done>
    GitJob submit(Work work, QObject *context, Done done)
    {
        using Result = std::invoke_result_t<Work &, GitBackend &, std::stop_token>;
        static_assert(std::is_constructible_v<Result, GitError>,
                      "work must return a GitResult<T>");
        static_assert(std::is_invocable_v<Done &, Result>,
                      "done must accept the GitResult<T> that work returns");

        Task task;
        // A null backend means the job was cancelled before it started.
        task.run = [this, work = std::move(work), done = std::move(done),
                    guard = QPointer<QObject>(context), guarded = context != nullptr](
                       GitBackend *git, std::stop_token stop) mutable {
            Result result = [&]() -> Result {
                if (!git)
                    return Result(gitCancelledError());
                try {
                    return work(*git, stop);
                } catch (const std::exception &e) {
                    GitError error;
                    error.kind = GitErrorKind::CommandFailed;
                    error.message = QString::fromUtf8(e.what());
                    return Result(std::move(error));
                }
            }();

            // `done` moves into the completion so the runner's thread, not
            // this one, is the one that calls and destroys it.
            complete([guard = std::move(guard), guarded, done = std::move(done),
                      result = std::move(result)]() mutable {
                if (guarded && !guard)
                    return;
                done(std::move(result));
            });
        };
        return enqueue(std::move(task));
    }

private slots:
    // Runs on the runner's thread. Invoked by name from complete(), which keeps
    // the queued call's payload inside Qt, where ThreadSanitizer cannot see it.
    void drainCompletions();

private:
    struct Task {
        std::stop_source stop;
        std::function<void(GitBackend *, std::stop_token)> run;
    };

    GitJob enqueue(Task task);
    void workerLoop(std::stop_token stop);
    void complete(std::function<void()> completion); // from the worker

    std::unique_ptr<GitBackend> m_backend; // only the worker touches this
    std::mutex m_mutex;                    // guards everything below
    std::condition_variable_any m_wake;
    std::deque<Task> m_queue;
    std::deque<std::function<void()>> m_completions; // finished jobs awaiting delivery
    bool m_drainPosted = false;
    std::stop_source m_running; // the job being run
    std::jthread m_worker;      // last, so it is joined before the rest goes away
};
