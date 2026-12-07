#include "directoryexpandworker.h"
#include "utils/archivevfs.h"

#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QImageReader>
#include <QRegularExpression>
#include <QSet>

DirectoryExpandWorker::DirectoryExpandWorker(QList<SelectedEntry> entries, QString formatsRegex)
    : entries(std::move(entries)), formatsRegex(std::move(formatsRegex)) {
}

bool DirectoryExpandWorker::isWorkerRunning() const {
    return isRunning.load(std::memory_order_acquire);
}

bool DirectoryExpandWorker::isCancellationRequested() const {
    return cancellationRequested.load(std::memory_order_acquire);
}

void DirectoryExpandWorker::requestStop() {
    cancellationRequested.store(true, std::memory_order_release);
}

void DirectoryExpandWorker::run() {
    isRunning.store(true, std::memory_order_release);

    const auto finish = [this]() {
        isRunning.store(false, std::memory_order_release);
        emit finished();
    };

    if (isCancellationRequested()) {
        finish();
        return;
    }

    QRegularExpression regex(formatsRegex, QRegularExpression::CaseInsensitiveOption);
    if (!regex.isValid()) {
        emit error(QStringLiteral("DirectoryExpandWorker: invalid supported-formats regex, aborting scan"));
        finish();
        return;
    }

    QSet<QString> visited;
    QList<QString> batch;
    batch.reserve(MAX_BATCH_SIZE);

    auto flushBatch = [this, &batch]() {
        if (!batch.isEmpty()) {
            QList<QString> readyPaths = std::move(batch);
            batch.clear();
            batch.reserve(MAX_BATCH_SIZE);
            emit pathsReady(std::move(readyPaths));
        }
    };

    auto tryAdd = [this, &visited, &batch, &flushBatch](const QString &filePath) {
        if (visited.contains(filePath))
            return true;
        if (visited.size() >= MAX_RESULT_COUNT) {
            emit resultLimitExceeded(MAX_RESULT_COUNT);
            return false;
        }
        visited.insert(filePath);
        batch << filePath;
        if (batch.size() >= MAX_BATCH_SIZE)
            flushBatch();
        return true;
    };

    auto tryAddArchiveOrFile = [&](const QString &filePath) -> bool {
        if (ArchiveVfs::isArchiveFile(filePath)) {
            bool ok = false;
            const QVector<ArchiveVfs::ArchiveEntryMeta> archiveEntries =
                ArchiveVfs::listEntries(filePath, &ok);
            if (!ok)
                return true;
            for (const auto &meta : archiveEntries) {
                if (isCancellationRequested())
                    return true;
                if (!tryAdd(meta.virtualPath))
                    return false;
            }
            return true;
        }
        return tryAdd(filePath);
    };

    bool limitWasExceeded = false;
    for (const SelectedEntry &entry : std::as_const(entries)) {
        if (isCancellationRequested() || limitWasExceeded)
            break;

        if (!entry.isDirectory) {
            limitWasExceeded = !tryAddArchiveOrFile(entry.path);
            continue;
        }

        QDirIterator it(entry.path, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            if (isCancellationRequested())
                break;
            QString filePath = QDir::fromNativeSeparators(it.next());
            const QString fileName = it.fileName();
            if (regex.match(fileName).hasMatch()) {
                if (ArchiveVfs::isArchiveFile(fileName)) {
                    if (!tryAddArchiveOrFile(filePath)) {
                        limitWasExceeded = true;
                        break;
                    }
                    continue;
                }
                if (!tryAdd(filePath)) {
                    limitWasExceeded = true;
                    break;
                }
            }
        }
    }

    if (!limitWasExceeded)
        flushBatch();
    finish();
}
