#include "thumbnailtaskregistry.h"

#include <algorithm>
#include <utility>

std::optional<ThumbnailTaskRegistry::LaunchPlan> ThumbnailTaskRegistry::enqueue(Request request) {
    const TaskKey key{request.source.path, request.targetSize};
    const auto activeTask = mActiveTasks.find(key);

    // Identical non-forced consumers can share an uncancelled active request,
    // except a full request cannot be satisfied by a cache-only lookup.
    if (activeTask != mActiveTasks.end() && !activeTask->cancelling &&
        request.crop == activeTask->crop && !request.force &&
        (request.cacheOnly || !activeTask->cacheOnly)) {
        activeTask->consumers.insert(request.consumerId);
        return std::nullopt;
    }

    if (activeTask != mActiveTasks.end()) {
        auto it = mPendingReruns.find(key);
        if (it != mPendingReruns.end()) {
            it->force = it->force || request.force;
            it->cacheOnly = it->cacheOnly && request.cacheOnly;
            it->crop = request.crop;
            it->priority = std::max(it->priority, request.priority);
            if (request.source.stamp)
                it->sourceStamp = std::move(request.source.stamp);
            it->consumers.insert(request.consumerId);
        } else {
            mPendingReruns.insert(
                key, PendingRerun{request.crop, request.force,
                                  request.cacheOnly, request.priority,
                                  std::move(request.source.stamp),
                                  {request.consumerId}});
        }
        return std::nullopt;
    }

    return startTask(std::move(request.source), request.targetSize, request.crop,
                     request.force, request.cacheOnly, request.priority,
                     {request.consumerId});
}

void ThumbnailTaskRegistry::cancel(const QString &path, QSize targetSize,
                                   ConsumerId consumerId) {
    const TaskKey key{path, targetSize};
    if (auto rerunIt = mPendingReruns.find(key); rerunIt != mPendingReruns.end()) {
        rerunIt->consumers.remove(consumerId);
        if (rerunIt->consumers.isEmpty())
            mPendingReruns.erase(rerunIt);
    }

    const auto activeIt = mActiveTasks.find(key);
    if (activeIt == mActiveTasks.end() || activeIt->cancelling)
        return;

    activeIt->consumers.remove(consumerId);
    if (activeIt->consumers.isEmpty())
        cancelActiveEntry(activeIt);
}

void ThumbnailTaskRegistry::cancelConsumer(ConsumerId consumerId) {
    for (auto it = mPendingReruns.begin(); it != mPendingReruns.end();) {
        it->consumers.remove(consumerId);
        if (it->consumers.isEmpty())
            it = mPendingReruns.erase(it);
        else
            ++it;
    }

    for (auto it = mActiveTasks.begin(); it != mActiveTasks.end(); ++it) {
        if (it->cancelling)
            continue;
        it->consumers.remove(consumerId);
        if (it->consumers.isEmpty())
            cancelActiveEntry(it);
    }
}

void ThumbnailTaskRegistry::cancelAll() {
    mPendingReruns.clear();
    for (auto it = mActiveTasks.begin(); it != mActiveTasks.end(); ++it) {
        it->consumers.clear();
        it->cancelling = true;
    }
    for (TaskRecord &record : mTasks) {
        record.cancellationRequested = true;
        record.stopSource.request_stop();
    }
}

ThumbnailTaskRegistry::CompletionResult ThumbnailTaskRegistry::complete(quint64 taskId) {
    const auto task = mTasks.find(taskId);
    if (task == mTasks.end())
        return {};

    const TaskKey key = task->key;
    const bool cancelled = task->cancellationRequested;
    removeLogicalTask(*task, taskId);
    mTasks.erase(task);

    CompletionResult result{
        .found = true,
        .cancelled = cancelled,
        .path = key.path,
        .targetSize = key.box,
        .nextLaunch = promotePendingRerun(key),
    };
    return result;
}

bool ThumbnailTaskRegistry::isIdle() const {
    return mTasks.isEmpty() && mPendingReruns.isEmpty();
}

int ThumbnailTaskRegistry::inFlightCount() const {
    return static_cast<int>(mTasks.size());
}

int ThumbnailTaskRegistry::activeKeyCount() const {
    return static_cast<int>(mActiveTasks.size());
}

int ThumbnailTaskRegistry::pendingRerunCount() const {
    return static_cast<int>(mPendingReruns.size());
}

bool ThumbnailTaskRegistry::isCancelling(const QString &path, QSize targetSize) const {
    const auto it = mActiveTasks.constFind(TaskKey{path, targetSize});
    return it != mActiveTasks.cend() && it->cancelling;
}

quint64 ThumbnailTaskRegistry::nextTaskId() {
    do {
        ++mNextTaskId;
    } while (mTasks.contains(mNextTaskId));
    return mNextTaskId;
}

ThumbnailTaskRegistry::LaunchPlan ThumbnailTaskRegistry::startTask(
    ThumbnailSource source, QSize targetSize, bool crop, bool force,
    bool cacheOnly, int priority, QSet<ConsumerId> consumers) {
    const TaskKey key{source.path, targetSize};
    const quint64 taskId = nextTaskId();
    std::stop_source stopSource;
    std::stop_token token = stopSource.get_token();

    mActiveTasks.insert(key, IndexedTask{crop, cacheOnly, false, taskId,
                                         std::move(consumers)});
    mTasks.insert(taskId, TaskRecord{key, std::move(stopSource), false});

    return LaunchPlan{
        .taskId = taskId,
        .source = std::move(source),
        .targetSize = targetSize,
        .crop = crop,
        .force = force,
        .cacheOnly = cacheOnly,
        .priority = priority,
        .cancellationToken = std::move(token),
    };
}

std::optional<ThumbnailTaskRegistry::LaunchPlan>
ThumbnailTaskRegistry::promotePendingRerun(const TaskKey &key) {
    if (mActiveTasks.contains(key))
        return std::nullopt;
    const auto rerunIt = mPendingReruns.find(key);
    if (rerunIt == mPendingReruns.end())
        return std::nullopt;

    PendingRerun rerun = std::move(rerunIt.value());
    mPendingReruns.erase(rerunIt);
    return startTask(ThumbnailSource{key.path, std::move(rerun.sourceStamp)},
                     key.box, rerun.crop, rerun.force, rerun.cacheOnly,
                     rerun.priority, std::move(rerun.consumers));
}

void ThumbnailTaskRegistry::cancelActiveEntry(
    QMap<TaskKey, IndexedTask>::iterator activeIt) {
    activeIt->cancelling = true;
    if (auto taskIt = mTasks.find(activeIt->taskId); taskIt != mTasks.end()) {
        taskIt->cancellationRequested = true;
        taskIt->stopSource.request_stop();
    }
}

void ThumbnailTaskRegistry::removeLogicalTask(const TaskRecord &record, quint64 taskId) {
    const auto active = mActiveTasks.constFind(record.key);
    if (active != mActiveTasks.cend() && active->taskId == taskId)
        mActiveTasks.remove(record.key);
}
