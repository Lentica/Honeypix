#pragma once

#include <QHash>
#include <QMap>
#include <QSet>
#include <QSize>
#include <QString>

#include <optional>
#include <stop_token>

#include "components/cache/thumbnailsourcestamp.h"

struct ThumbnailSource {
    QString path;
    std::optional<ThumbnailSourceStamp> stamp;
};

// Pure state machine tracking logical thumbnail tasks, per-consumer interest,
// per-task stop sources, and sequential reruns. Keeps a cancelled task's key
// active until its physical worker reports completion so a rerun for the same
// key never executes concurrently with a still-stopping worker.
class ThumbnailTaskRegistry final {
public:
    using ConsumerId = quintptr;
    static constexpr ConsumerId kDefaultConsumerId = 0;

    struct Request {
        ThumbnailSource source;
        QSize targetSize;
        bool crop = false;
        bool force = false;
        bool cacheOnly = false;
        int priority = 0;
        ConsumerId consumerId = kDefaultConsumerId;
    };

    struct LaunchPlan {
        quint64 taskId = 0;
        ThumbnailSource source;
        QSize targetSize;
        bool crop = false;
        bool force = false;
        bool cacheOnly = false;
        int priority = 0;
        std::stop_token cancellationToken;
    };

    struct CompletionResult {
        bool found = false;
        bool cancelled = false;
        QString path;
        QSize targetSize;
        std::optional<LaunchPlan> nextLaunch;
    };

    // Registers consumer interest in request. Returns a LaunchPlan when a new
    // worker task should be started immediately; returns std::nullopt when
    // sharing an active task or deferring into a pending rerun.
    [[nodiscard]] std::optional<LaunchPlan> enqueue(Request request);

    // Withdraws consumerId's interest in (path, targetSize). Requests stop on
    // the active worker when no consumer remains, without launching a rerun
    // until the active worker reports completion.
    void cancel(const QString &path, QSize targetSize,
                ConsumerId consumerId = kDefaultConsumerId);

    // Withdraws consumerId's interest across all active and pending tasks.
    void cancelConsumer(ConsumerId consumerId);

    // Marks every active task as cancelling and clears pending reruns.
    void cancelAll();

    // Finalizes taskId upon worker completion and promotes any pending rerun for
    // the same key once no active task occupies it.
    [[nodiscard]] CompletionResult complete(quint64 taskId);

    [[nodiscard]] bool isIdle() const;
    [[nodiscard]] int inFlightCount() const;
    [[nodiscard]] int activeKeyCount() const;
    [[nodiscard]] int pendingRerunCount() const;
    [[nodiscard]] bool isCancelling(const QString &path, QSize targetSize) const;

private:
    struct TaskKey {
        QString path;
        QSize box;

        friend bool operator<(const TaskKey &left, const TaskKey &right) {
            if (left.path != right.path)
                return left.path < right.path;
            if (left.box.width() != right.box.width())
                return left.box.width() < right.box.width();
            return left.box.height() < right.box.height();
        }
    };

    struct IndexedTask {
        bool crop = false;
        bool cacheOnly = false;
        bool cancelling = false;
        quint64 taskId = 0;
        QSet<ConsumerId> consumers;
    };

    struct TaskRecord {
        TaskKey key;
        std::stop_source stopSource;
        bool cancellationRequested = false;
    };

    struct PendingRerun {
        bool crop = false;
        bool force = false;
        bool cacheOnly = false;
        int priority = 0;
        std::optional<ThumbnailSourceStamp> sourceStamp;
        QSet<ConsumerId> consumers;
    };

    [[nodiscard]] quint64 nextTaskId();
    [[nodiscard]] LaunchPlan startTask(ThumbnailSource source, QSize targetSize,
                                       bool crop, bool force, bool cacheOnly,
                                       int priority, QSet<ConsumerId> consumers);
    [[nodiscard]] std::optional<LaunchPlan> promotePendingRerun(const TaskKey &key);
    void cancelActiveEntry(QMap<TaskKey, IndexedTask>::iterator activeIt);
    void removeLogicalTask(const TaskRecord &record, quint64 taskId);

    QMap<TaskKey, IndexedTask> mActiveTasks;
    QHash<quint64, TaskRecord> mTasks;
    QMap<TaskKey, PendingRerun> mPendingReruns;
    quint64 mNextTaskId = 0;
};
