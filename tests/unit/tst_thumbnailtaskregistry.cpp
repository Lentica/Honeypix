#include <QSize>
#include <QTest>

#include "components/thumbnailer/thumbnailtaskregistry.h"
#include "testsuites.h"

namespace {
using namespace Qt::StringLiterals;

constexpr QSize kTargetSize(256, 192);
constexpr ThumbnailTaskRegistry::ConsumerId kConsumerA = 100;
constexpr ThumbnailTaskRegistry::ConsumerId kConsumerB = 101;
constexpr ThumbnailTaskRegistry::ConsumerId kConsumerC = 102;
} // namespace

class ThumbnailTaskRegistryTests : public QObject {
  Q_OBJECT

private slots:
  void sharedTaskStaysActiveUntilAllConsumersCancel() {
    ThumbnailTaskRegistry registry;
    const QString path = u"C:/images/sample.jpg"_s;

    const auto first = registry.enqueue({
        .source = {path, std::nullopt},
        .targetSize = kTargetSize,
        .consumerId = kConsumerA,
    });
    QVERIFY(first.has_value());
    QCOMPARE(registry.inFlightCount(), 1);
    QVERIFY(!first->cancellationToken.stop_requested());

    // Same crop and non-forced request shares the active task.
    const auto shared = registry.enqueue({
        .source = {path, std::nullopt},
        .targetSize = kTargetSize,
        .consumerId = kConsumerB,
    });
    QVERIFY(!shared.has_value());
    QCOMPARE(registry.inFlightCount(), 1);

    // Cancelling one consumer (e.g. folder cover) leaves the other intact.
    registry.cancel(path, kTargetSize, kConsumerA);
    QVERIFY(!first->cancellationToken.stop_requested());
    QVERIFY(!registry.isCancelling(path, kTargetSize));

    // Cancelling the remaining consumer requests stop and keeps the task
    // identity until completion arrives.
    registry.cancel(path, kTargetSize, kConsumerB);
    QVERIFY(first->cancellationToken.stop_requested());
    QVERIFY(registry.isCancelling(path, kTargetSize));
    QCOMPARE(registry.inFlightCount(), 1);

    const auto completed = registry.complete(first->taskId);
    QVERIFY(completed.found);
    QVERIFY(completed.cancelled);
    QVERIFY(!completed.nextLaunch.has_value());
    QVERIFY(registry.isIdle());
  }

  void rerunWaitsForCancelledWorkerCompletionBeforeStarting() {
    ThumbnailTaskRegistry registry;
    const QString path = u"C:/images/vector.ai"_s;

    const auto initial = registry.enqueue({
        .source = {path, std::nullopt},
        .targetSize = kTargetSize,
        .crop = false,
        .consumerId = kConsumerA,
    });
    QVERIFY(initial.has_value());

    // Another consumer asks for a different variant (queued as pending rerun).
    const auto variant = registry.enqueue({
        .source = {path, std::nullopt},
        .targetSize = kTargetSize,
        .crop = true,
        .consumerId = kConsumerB,
    });
    QVERIFY(!variant.has_value());
    QCOMPARE(registry.pendingRerunCount(), 1);

    // Cancelling consumer A stops the initial task, but must NOT launch the
    // rerun concurrently while the initial worker may still be unwinding.
    registry.cancel(path, kTargetSize, kConsumerA);
    QVERIFY(initial->cancellationToken.stop_requested());
    QVERIFY(registry.isCancelling(path, kTargetSize));
    QCOMPARE(registry.inFlightCount(), 1);
    QCOMPARE(registry.pendingRerunCount(), 1);

    // A third consumer requesting the original variant while task 1 is still
    // stopping must also wait in pendingReruns instead of starting in parallel.
    const auto reenter = registry.enqueue({
        .source = {path, std::nullopt},
        .targetSize = kTargetSize,
        .crop = false,
        .consumerId = kConsumerC,
    });
    QVERIFY(!reenter.has_value());
    QCOMPARE(registry.inFlightCount(), 1);

    // Once the cancelled worker finishes, the pending rerun launches cleanly.
    const auto completed = registry.complete(initial->taskId);
    QVERIFY(completed.found);
    QVERIFY(completed.cancelled);
    QVERIFY(completed.nextLaunch.has_value());
    QCOMPARE(completed.nextLaunch->crop, false);
    QCOMPARE(registry.inFlightCount(), 1);
    QVERIFY(!registry.isCancelling(path, kTargetSize));

    const auto finished = registry.complete(completed.nextLaunch->taskId);
    QVERIFY(finished.found);
    QVERIFY(!finished.cancelled);
    QVERIFY(!finished.nextLaunch.has_value());
    QVERIFY(registry.isIdle());
  }

  void cancelConsumerWithdrawsBothActiveAndPendingRequests() {
    ThumbnailTaskRegistry registry;
    const QString path1 = u"C:/images/one.jpg"_s;
    const QString path2 = u"C:/images/two.jpg"_s;

    const auto task1 = registry.enqueue({
        .source = {path1, std::nullopt},
        .targetSize = kTargetSize,
        .consumerId = kConsumerA,
    });
    QVERIFY(task1.has_value());

    // Consumer A queues a forced rerun on path1 and shares path2 with B.
    QVERIFY(!registry.enqueue({
        .source = {path1, std::nullopt},
        .targetSize = kTargetSize,
        .force = true,
        .consumerId = kConsumerA,
    }).has_value());

    const auto task2 = registry.enqueue({
        .source = {path2, std::nullopt},
        .targetSize = kTargetSize,
        .consumerId = kConsumerB,
    });
    QVERIFY(task2.has_value());
    QVERIFY(!registry.enqueue({
        .source = {path2, std::nullopt},
        .targetSize = kTargetSize,
        .consumerId = kConsumerA,
    }).has_value());

    registry.cancelConsumer(kConsumerA);
    QVERIFY(task1->cancellationToken.stop_requested());
    QCOMPARE(registry.pendingRerunCount(), 0);
    QVERIFY(!task2->cancellationToken.stop_requested());

    const auto completed1 = registry.complete(task1->taskId);
    QVERIFY(completed1.cancelled);
    QVERIFY(!completed1.nextLaunch.has_value());

    const auto completed2 = registry.complete(task2->taskId);
    QVERIFY(!completed2.cancelled);
    QVERIFY(registry.isIdle());
  }

  void cancelAllStopsActiveTasksAndDefersNewRequestsUntilCompletion() {
    ThumbnailTaskRegistry registry;
    const QString path = u"C:/images/a.png"_s;

    const auto first = registry.enqueue({
        .source = {path, std::nullopt},
        .targetSize = kTargetSize,
        .consumerId = kConsumerA,
    });
    QVERIFY(first.has_value());

    registry.cancelAll();
    QVERIFY(first->cancellationToken.stop_requested());
    QVERIFY(registry.isCancelling(path, kTargetSize));

    const auto readded = registry.enqueue({
        .source = {path, std::nullopt},
        .targetSize = kTargetSize,
        .consumerId = kConsumerA,
    });
    QVERIFY(!readded.has_value());
    QCOMPARE(registry.inFlightCount(), 1);

    const auto completed = registry.complete(first->taskId);
    QVERIFY(completed.cancelled);
    QVERIFY(completed.nextLaunch.has_value());
  }

  void cacheOnlySharesFullTaskAndFullRequestUpgradesCacheOnlyTask() {
    ThumbnailTaskRegistry registry;
    const QString pathFull = u"C:/images/full.jpg"_s;
    const QString pathCache = u"C:/images/cached.jpg"_s;

    // A cache-only consumer shares an already running full decode.
    const auto full = registry.enqueue({
        .source = {pathFull, std::nullopt},
        .targetSize = kTargetSize,
        .cacheOnly = false,
        .consumerId = kConsumerA,
    });
    QVERIFY(full.has_value());
    QVERIFY(!full->cacheOnly);
    QVERIFY(!registry.enqueue({
        .source = {pathFull, std::nullopt},
        .targetSize = kTargetSize,
        .cacheOnly = true,
        .consumerId = kConsumerB,
    }).has_value());
    QCOMPARE(registry.inFlightCount(), 1);
    QCOMPARE(registry.pendingRerunCount(), 0);

    // Conversely, a full decode request arriving while a cache-only lookup is
    // running queues a full rerun instead of sharing the cache-only task.
    const auto cacheOnly = registry.enqueue({
        .source = {pathCache, std::nullopt},
        .targetSize = kTargetSize,
        .cacheOnly = true,
        .consumerId = kConsumerA,
    });
    QVERIFY(cacheOnly.has_value());
    QVERIFY(cacheOnly->cacheOnly);
    QVERIFY(!registry.enqueue({
        .source = {pathCache, std::nullopt},
        .targetSize = kTargetSize,
        .cacheOnly = false,
        .consumerId = kConsumerB,
    }).has_value());
    QCOMPARE(registry.pendingRerunCount(), 1);

    const auto missDone = registry.complete(cacheOnly->taskId);
    QVERIFY(missDone.found);
    QVERIFY(!missDone.cancelled);
    QVERIFY(missDone.nextLaunch.has_value());
    QVERIFY(!missDone.nextLaunch->cacheOnly);

    QVERIFY(registry.complete(full->taskId).found);
    QVERIFY(registry.complete(missDone.nextLaunch->taskId).found);
    QVERIFY(registry.isIdle());
  }
};

int runThumbnailTaskRegistryTests(int argc, char **argv) {
  ThumbnailTaskRegistryTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "tst_thumbnailtaskregistry.moc"
