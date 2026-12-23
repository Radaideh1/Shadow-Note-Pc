// A loop shared between this thread and whatever cores are free.
#pragma once
#include <QSemaphore>
#include <QThreadPool>
#include <atomic>

namespace sn {

/// Calls work(0) … work(n - 1), several at once when there are free threads, and returns when all are done.
template <typename Work> void parallelFor(qsizetype n, Work work) {
    std::atomic<qsizetype> next{0};
    auto run = [&] {
        for (qsizetype i; (i = next.fetch_add(1)) < n;) work(i);
    };
    QThreadPool *pool = QThreadPool::globalInstance();
    QSemaphore done;
    int helpers = 0;
    while (helpers + 1 < n && helpers + 1 < pool->maxThreadCount() && pool->tryStart([&] { run(); done.release(); })) ++helpers;
    run();
    done.acquire(helpers);
}

} // namespace sn
