#include "archivevfs.h"

#include "utils/formatregistry.h"
#include "utils/stuff.h"

#include "3rdparty/kimageformats/sevenzipreader_p.h"
#include "3rdparty/kimageformats/zipreader_p.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "dll.hpp"

#include <QCache>
#include <QCollator>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <limits>
#include <memory>
#include <utility>

namespace {

enum class ArchiveKind {
    None,
    Zip,
    SevenZip,
    Rar
};

constexpr quint32 kMaxRarScannedEntries = 200'000U;
constexpr quint32 kMaxAcceptedEntries = 100'000U;
constexpr qsizetype kMaxSessions = 4;
constexpr qsizetype kMaxDataCacheBytes = 64 * 1024 * 1024;
constexpr qsizetype kMaxSingleCachedEntryBytes = 16 * 1024 * 1024;

QString normalizeArchivePath(const QString &path) {
    if (path.isEmpty())
        return {};
    return QDir::cleanPath(QDir::fromNativeSeparators(QFileInfo(path).absoluteFilePath()));
}

QString archiveLookupKey(const QString &archivePath) {
    return normalizeArchivePath(archivePath).toCaseFolded();
}

QString normalizeInnerPath(QString path) {
    path.replace(u'\\', u'/');
    while (path.startsWith(u'/'))
        path.remove(0, 1);
    return path;
}

ArchiveKind archiveKindForPath(const QString &pathOrName) {
    const qsizetype dot = pathOrName.lastIndexOf(u'.');
    if (dot < 0)
        return ArchiveKind::None;
    const QString ext = pathOrName.mid(dot + 1).toLower();
    if (ext == QLatin1String("zip") || ext == QLatin1String("cbz"))
        return ArchiveKind::Zip;
    if (ext == QLatin1String("7z") || ext == QLatin1String("cb7"))
        return ArchiveKind::SevenZip;
    if (ext == QLatin1String("rar") || ext == QLatin1String("cbr"))
        return ArchiveKind::Rar;
    return ArchiveKind::None;
}

bool isHiddenOrJunkEntry(const QString &normalizedPath) {
    if (normalizedPath.isEmpty())
        return true;
    const QStringList parts = normalizedPath.split(u'/', Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return true;
    for (const QString &part : parts) {
        if (part == u".." || part == u"." || part.startsWith(u'.')
            || part.compare(u"__MACOSX", Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

const QSet<QString> &allowedInnerExtensions() {
    static const QSet<QString> allowed = []() {
        QSet<QString> set = FormatRegistry::supportedExtensionSet();
        // Exclude container archives and disk-path-only preview formats.
        static constexpr const char *kExcluded[] = {
            "zip", "cbz", "7z", "cb7", "rar", "cbr",
            "blend", "djvu", "djv", "ttf", "otf", "ttc"
        };
        for (const char *ext : kExcluded)
            set.remove(QString::fromLatin1(ext));
        return set;
    }();
    return allowed;
}

std::filesystem::file_time_type outerArchiveModifyTime(const QString &archivePath) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(toStdString(archivePath), ec);
    return ec ? std::filesystem::file_time_type{} : t;
}

// -----------------------------------------------------------------------------
// Persistent RAR reader with forward-cursor reuse for solid archives.
// -----------------------------------------------------------------------------

struct RarUniqueHandleDeleter {
    void operator()(HANDLE h) const noexcept {
        if (h)
            RARCloseArchive(h);
    }
};
using RarUniqueHandle = std::unique_ptr<void, RarUniqueHandleDeleter>;

struct RarExtractContext {
    QByteArray *data = nullptr;
    quint64 maxBytes = 0;
    bool aborted = false;
};

int rarVolumeReply(LPARAM p2) noexcept {
    return p2 == RAR_VOL_NOTIFY ? 1 : -1;
}

int CALLBACK rarListCallback(UINT msg, LPARAM, LPARAM, LPARAM p2) {
    switch (msg) {
    case UCM_CHANGEVOLUME:
    case UCM_CHANGEVOLUMEW:
        return rarVolumeReply(p2);
    case UCM_NEEDPASSWORD:
    case UCM_NEEDPASSWORDW:
        return -1;
    default:
        return -1;
    }
}

int CALLBACK rarExtractCallback(UINT msg, LPARAM userData, LPARAM p1, LPARAM p2) {
    switch (msg) {
    case UCM_PROCESSDATA: {
        auto *ctx = reinterpret_cast<RarExtractContext *>(static_cast<uintptr_t>(userData));
        if (!ctx || ctx->aborted || !ctx->data)
            return -1;
        if (p2 <= 0)
            return 1;
        const auto *addr = reinterpret_cast<const char *>(static_cast<uintptr_t>(p1));
        const auto count = static_cast<quint64>(static_cast<DWORD_PTR>(p2));
        const auto currentSize = static_cast<quint64>(ctx->data->size());
        if (count > ctx->maxBytes || currentSize > ctx->maxBytes - count) {
            ctx->aborted = true;
            return -1;
        }
        ctx->data->append(addr, static_cast<qsizetype>(count));
        return 1;
    }
    case UCM_CHANGEVOLUME:
    case UCM_CHANGEVOLUMEW:
        return rarVolumeReply(p2);
    case UCM_NEEDPASSWORD:
    case UCM_NEEDPASSWORDW:
        return -1;
    default:
        return -1;
    }
}

class PersistentRarReader {
public:
    struct IndexedRarEntry {
        quint32 archiveOrder = 0;
        ArchiveVfs::ArchiveEntryMeta meta;
    };

    ~PersistentRarReader() {
        close();
    }

    bool initialize(const QString &archivePath, quint64 archiveSize,
                    std::filesystem::file_time_type fallbackTime,
                    QVector<IndexedRarEntry> &outEntries) {
        close();
        outEntries.clear();
        if (archivePath.isEmpty() || archiveSize == 0)
            return false;

        m_archivePath = archivePath;
        const std::wstring wpath = archivePath.toStdWString();

        RAROpenArchiveDataEx openData{};
        openData.ArcNameW = const_cast<wchar_t *>(wpath.c_str());
        openData.OpenMode = RAR_OM_LIST;
        openData.OpFlags = ROADOF_SHARED;
        openData.Callback = rarListCallback;

        RarUniqueHandle handle(RAROpenArchiveEx(&openData));
        if (!handle || openData.OpenResult != ERAR_SUCCESS)
            return false;
        if (openData.Flags & ROADF_ENCHEADERS)
            return false;

        m_isSolid = (openData.Flags & ROADF_SOLID) != 0;
        constexpr size_t kNameBufChars = sizeof(RARHeaderDataEx::FileNameW) / sizeof(wchar_t);

        quint32 scanOrder = 0;
        while (scanOrder < kMaxRarScannedEntries) {
            RARHeaderDataEx header{};
            const int readResult = RARReadHeaderEx(handle.get(), &header);
            if (readResult == ERAR_END_ARCHIVE || readResult != ERAR_SUCCESS)
                break;

            const int skipResult = RARProcessFileW(handle.get(), RAR_SKIP, nullptr, nullptr);
            if (skipResult != ERAR_SUCCESS && skipResult != ERAR_END_ARCHIVE)
                break;

            if (header.Flags & RHDF_DIRECTORY) {
                ++scanOrder;
                continue;
            }
            if (header.Flags & RHDF_ENCRYPTED) {
                if (m_isSolid)
                    break;
                ++scanOrder;
                continue;
            }

            QString innerPath = QString::fromWCharArray(header.FileNameW);
            if (innerPath.isEmpty() || static_cast<size_t>(innerPath.size()) >= kNameBufChars - 1) {
                ++scanOrder;
                continue;
            }
            innerPath = normalizeInnerPath(std::move(innerPath));
            if (!ArchiveVfs::isSupportedInnerFile(innerPath)) {
                ++scanOrder;
                continue;
            }

            const quint64 unpSize = static_cast<quint64>(header.UnpSize)
                | (static_cast<quint64>(header.UnpSizeHigh) << 32);
            if (unpSize == 0 || unpSize > ArchiveVfs::kDefaultMaxEntryBytes) {
                ++scanOrder;
                continue;
            }

            if (outEntries.size() >= static_cast<qsizetype>(kMaxAcceptedEntries))
                break;

            ArchiveVfs::ArchiveEntryMeta meta;
            meta.entryPath = innerPath;
            meta.virtualPath = ArchiveVfs::makeEntryPath(archivePath, innerPath);
            meta.fileName = ArchiveVfs::fileName(meta.virtualPath);
            meta.uncompressedSize = unpSize;
            meta.modifyTime = fallbackTime;
            outEntries.push_back({scanOrder, std::move(meta)});
            ++scanOrder;
        }

        m_initialized = !outEntries.isEmpty();
        return m_initialized;
    }

    bool extractEntry(quint32 targetOrder, quint64 maxBytes, QByteArray &outData) {
        outData.clear();
        if (!m_initialized || maxBytes == 0)
            return false;

        // Re-use the open extraction stream if we can advance forward to targetOrder.
        if (!m_extractHandle || targetOrder < m_nextOrder) {
            if (!reopenExtractStream())
                return false;
        }

        m_extractContext.data = &outData;
        m_extractContext.maxBytes = maxBytes;
        m_extractContext.aborted = false;

        while (m_nextOrder <= targetOrder) {
            RARHeaderDataEx header{};
            const int readResult = RARReadHeaderEx(m_extractHandle.get(), &header);
            if (readResult != ERAR_SUCCESS) {
                closeExtractStream();
                outData.clear();
                return false;
            }

            if (m_nextOrder == targetOrder) {
                const int procResult = RARProcessFileW(m_extractHandle.get(), RAR_TEST, nullptr, nullptr);
                ++m_nextOrder;
                if (procResult != ERAR_SUCCESS || m_extractContext.aborted || outData.isEmpty()) {
                    closeExtractStream();
                    outData.clear();
                    return false;
                }
                m_extractContext.data = nullptr;
                return true;
            }

            const int skipResult = RARProcessFileW(m_extractHandle.get(), RAR_SKIP, nullptr, nullptr);
            ++m_nextOrder;
            if (skipResult != ERAR_SUCCESS && skipResult != ERAR_END_ARCHIVE) {
                closeExtractStream();
                outData.clear();
                return false;
            }
        }

        m_extractContext.data = nullptr;
        return false;
    }

    void close() {
        closeExtractStream();
        m_archivePath.clear();
        m_isSolid = false;
        m_initialized = false;
    }

private:
    bool reopenExtractStream() {
        closeExtractStream();
        const std::wstring wpath = m_archivePath.toStdWString();
        m_extractContext = {};

        RAROpenArchiveDataEx openData{};
        openData.ArcNameW = const_cast<wchar_t *>(wpath.c_str());
        openData.OpenMode = RAR_OM_EXTRACT;
        openData.OpFlags = ROADOF_SHARED;
        openData.Callback = rarExtractCallback;
        openData.UserData = reinterpret_cast<LPARAM>(&m_extractContext);

        RarUniqueHandle handle(RAROpenArchiveEx(&openData));
        if (!handle || openData.OpenResult != ERAR_SUCCESS || (openData.Flags & ROADF_ENCHEADERS))
            return false;

        m_extractHandle = std::move(handle);
        m_nextOrder = 0;
        return true;
    }

    void closeExtractStream() {
        m_extractHandle.reset();
        m_nextOrder = 0;
        m_extractContext = {};
    }

    QString m_archivePath;
    bool m_isSolid = false;
    bool m_initialized = false;
    RarUniqueHandle m_extractHandle;
    quint32 m_nextOrder = 0;
    RarExtractContext m_extractContext;
};

// -----------------------------------------------------------------------------
// Pooled ArchiveSession holding an indexed directory + active backend handle.
// -----------------------------------------------------------------------------

struct ArchiveSession {
    struct EntryRecord {
        quint32 backendIndex = 0;
        quint64 compressedSize = 0;
        ArchiveVfs::ArchiveEntryMeta meta;
    };

    QMutex mutex;
    QString archivePath;
    ArchiveKind kind = ArchiveKind::None;
    quint64 archiveSize = 0;
    std::filesystem::file_time_type archiveMtime{};
    qint64 archiveLastModifiedMs = 0;
    bool valid = false;

    QFile file;
    WynpixZipInternal::DeviceReadContext zipContext;
    WynpixZipInternal::ZipReader zipReader;
    WynpixSevenZipInternal::SevenZipReader sevenZipReader;
    PersistentRarReader rarReader;

    QVector<EntryRecord> entries;
    QHash<QString, int> entryLookup; // case-folded internal entryPath -> index in entries
    quint64 lastUsedTick = 0;

    bool matchesDisk(quint64 currentSize, std::filesystem::file_time_type currentMtime) const {
        return valid && archiveSize == currentSize && archiveMtime == currentMtime;
    }

    bool openAndIndex(const QString &normalizedPath, quint64 currentSize,
                      std::filesystem::file_time_type currentMtime, qint64 lastModMs) {
        archivePath = normalizedPath;
        kind = archiveKindForPath(normalizedPath);
        archiveSize = currentSize;
        archiveMtime = currentMtime;
        archiveLastModifiedMs = lastModMs;
        valid = false;
        entries.clear();
        entryLookup.clear();

        if (kind == ArchiveKind::None || archiveSize == 0)
            return false;

        if (kind == ArchiveKind::Zip) {
            file.setFileName(archivePath);
            if (!file.open(QIODevice::ReadOnly))
                return false;
            zipContext.device = &file;
            zipContext.archiveSize = archiveSize;
            zipContext.failed = false;
            if (!zipReader.initialize(zipContext))
                return false;

            const quint32 count = zipReader.entryCount();
            entries.reserve(static_cast<qsizetype>(std::min<quint32>(count, kMaxAcceptedEntries)));
            for (quint32 i = 0; i < count; ++i) {
                WynpixZipInternal::ZipEntryStat stat;
                if (!zipReader.entryStat(i, stat))
                    return false;
                const QString inner = normalizeInnerPath(stat.name);
                if (stat.directory || stat.encrypted || !stat.supported
                    || !ArchiveVfs::isSupportedInnerFile(inner)
                    || stat.compressedSize == 0 || stat.uncompressedSize == 0
                    || stat.compressedSize > ArchiveVfs::kDefaultMaxEntryBytes
                    || stat.uncompressedSize > ArchiveVfs::kDefaultMaxEntryBytes) {
                    continue;
                }
                if (entries.size() >= static_cast<qsizetype>(kMaxAcceptedEntries))
                    break;
                EntryRecord rec;
                rec.backendIndex = stat.index;
                rec.compressedSize = stat.compressedSize;
                rec.meta.entryPath = inner;
                rec.meta.virtualPath = ArchiveVfs::makeEntryPath(archivePath, inner);
                rec.meta.fileName = ArchiveVfs::fileName(rec.meta.virtualPath);
                rec.meta.uncompressedSize = stat.uncompressedSize;
                rec.meta.modifyTime = currentMtime;
                entries.push_back(std::move(rec));
            }
        } else if (kind == ArchiveKind::SevenZip) {
            file.setFileName(archivePath);
            if (!file.open(QIODevice::ReadOnly))
                return false;
            if (!sevenZipReader.initialize(&file, archiveSize))
                return false;

            const quint32 count = sevenZipReader.entryCount();
            entries.reserve(static_cast<qsizetype>(std::min<quint32>(count, kMaxAcceptedEntries)));
            for (quint32 i = 0; i < count; ++i) {
                WynpixSevenZipInternal::SevenZipEntryStat stat;
                if (!sevenZipReader.entryStat(i, stat))
                    return false;
                const QString inner = normalizeInnerPath(stat.name);
                if (stat.directory || !ArchiveVfs::isSupportedInnerFile(inner)
                    || stat.uncompressedSize == 0
                    || stat.uncompressedSize > ArchiveVfs::kDefaultMaxEntryBytes) {
                    continue;
                }
                if (entries.size() >= static_cast<qsizetype>(kMaxAcceptedEntries))
                    break;
                EntryRecord rec;
                rec.backendIndex = stat.index;
                rec.meta.entryPath = inner;
                rec.meta.virtualPath = ArchiveVfs::makeEntryPath(archivePath, inner);
                rec.meta.fileName = ArchiveVfs::fileName(rec.meta.virtualPath);
                rec.meta.uncompressedSize = stat.uncompressedSize;
                rec.meta.modifyTime = currentMtime;
                entries.push_back(std::move(rec));
            }
        } else if (kind == ArchiveKind::Rar) {
            QVector<PersistentRarReader::IndexedRarEntry> rarEntries;
            if (!rarReader.initialize(archivePath, archiveSize, currentMtime, rarEntries))
                return false;
            entries.reserve(rarEntries.size());
            for (auto &e : rarEntries) {
                EntryRecord rec;
                rec.backendIndex = e.archiveOrder;
                rec.meta = std::move(e.meta);
                entries.push_back(std::move(rec));
            }
        }

        if (entries.isEmpty())
            return false;

        static QCollator naturalCollator = []() {
            QCollator c;
            c.setNumericMode(true);
            c.setCaseSensitivity(Qt::CaseInsensitive);
            return c;
        }();
        std::sort(entries.begin(), entries.end(), [](const EntryRecord &a, const EntryRecord &b) {
            const int cmp = naturalCollator.compare(a.meta.entryPath, b.meta.entryPath);
            if (cmp != 0)
                return cmp < 0;
            return QString::compare(a.meta.entryPath, b.meta.entryPath, Qt::CaseSensitive) < 0;
        });

        entryLookup.reserve(entries.size());
        for (int i = 0; i < entries.size(); ++i)
            entryLookup.insert(entries.at(i).meta.entryPath.toCaseFolded(), i);

        valid = true;
        return true;
    }

    bool extract(const EntryRecord &rec, quint64 maxBytes, QByteArray &outData) {
        if (!valid)
            return false;
        const quint64 limit = std::min(maxBytes, ArchiveVfs::kDefaultMaxEntryBytes);
        if (rec.meta.uncompressedSize > limit)
            return false;

        switch (kind) {
        case ArchiveKind::Zip:
            return zipReader.extractEntry(rec.backendIndex, rec.meta.uncompressedSize,
                                          outData, rec.compressedSize);
        case ArchiveKind::SevenZip:
            return sevenZipReader.extractEntry(rec.backendIndex, rec.meta.uncompressedSize, outData);
        case ArchiveKind::Rar:
            return rarReader.extractEntry(rec.backendIndex, rec.meta.uncompressedSize, outData);
        case ArchiveKind::None:
            return false;
        }
        return false;
    }
};

struct CachedEntryPayload {
    quint64 archiveSize = 0;
    std::filesystem::file_time_type archiveMtime{};
    QByteArray bytes;
};

class ArchiveSessionPool {
public:
    static ArchiveSessionPool &instance() {
        static ArchiveSessionPool pool;
        return pool;
    }

    std::shared_ptr<ArchiveSession> acquireSession(const QString &rawArchivePath) {
        const QString archivePath = normalizeArchivePath(rawArchivePath);
        const QString key = archiveLookupKey(archivePath);
        if (key.isEmpty())
            return nullptr;

        std::error_code ec;
        const auto stdPath = toStdString(archivePath);
        if (!std::filesystem::is_regular_file(stdPath, ec) || ec)
            return nullptr;
        const quint64 currentSize = std::filesystem::file_size(stdPath, ec);
        if (ec || currentSize == 0)
            return nullptr;
        const auto currentMtime = outerArchiveModifyTime(archivePath);
        const qint64 lastModMs = QFileInfo(archivePath).lastModified().toMSecsSinceEpoch();

        {
            QMutexLocker poolLock(&m_poolMutex);
            auto it = m_sessions.find(key);
            if (it != m_sessions.end()) {
                std::shared_ptr<ArchiveSession> existing = it.value();
                if (existing->matchesDisk(currentSize, currentMtime)) {
                    existing->lastUsedTick = ++m_tick;
                    return existing;
                }
                m_sessions.erase(it);
            }
        }

        // Open and index outside the pool mutex so other archives aren't blocked.
        auto created = std::make_shared<ArchiveSession>();
        if (!created->openAndIndex(archivePath, currentSize, currentMtime, lastModMs))
            return nullptr;

        QMutexLocker poolLock(&m_poolMutex);
        auto it = m_sessions.find(key);
        if (it != m_sessions.end() && it.value()->matchesDisk(currentSize, currentMtime)) {
            it.value()->lastUsedTick = ++m_tick;
            return it.value();
        }
        while (m_sessions.size() >= kMaxSessions) {
            auto oldest = m_sessions.begin();
            for (auto scan = m_sessions.begin(); scan != m_sessions.end(); ++scan) {
                if (scan.value()->lastUsedTick < oldest.value()->lastUsedTick)
                    oldest = scan;
            }
            m_sessions.erase(oldest);
        }
        created->lastUsedTick = ++m_tick;
        m_sessions.insert(key, created);
        return created;
    }

    bool tryReadCachedData(const QString &virtualKey,
                           quint64 archiveSize,
                           std::filesystem::file_time_type archiveMtime,
                           QByteArray &outData) {
        QMutexLocker lock(&m_dataMutex);
        if (auto *cached = m_dataCache.object(virtualKey)) {
            if (cached->archiveSize == archiveSize && cached->archiveMtime == archiveMtime) {
                outData = cached->bytes;
                return true;
            }
            m_dataCache.remove(virtualKey);
        }
        return false;
    }

    void storeCachedData(const QString &virtualKey,
                         quint64 archiveSize,
                         std::filesystem::file_time_type archiveMtime,
                         const QByteArray &data) {
        if (data.isEmpty() || data.size() > kMaxSingleCachedEntryBytes)
            return;
        auto *payload = new CachedEntryPayload{archiveSize, archiveMtime, data};
        QMutexLocker lock(&m_dataMutex);
        m_dataCache.insert(virtualKey, payload, std::max<qsizetype>(1, data.size()));
    }

    void invalidate(const QString &rawArchivePath) {
        const QString key = archiveLookupKey(rawArchivePath);
        if (key.isEmpty())
            return;
        {
            QMutexLocker poolLock(&m_poolMutex);
            m_sessions.remove(key);
        }
        {
            QMutexLocker dataLock(&m_dataMutex);
            const QString prefix = key + ArchiveVfs::kEntrySeparator;
            const QStringList keys = m_dataCache.keys();
            for (const QString &k : keys) {
                if (k.startsWith(prefix))
                    m_dataCache.remove(k);
            }
        }
    }

private:
    ArchiveSessionPool() : m_dataCache(kMaxDataCacheBytes) {}

    QMutex m_poolMutex;
    QHash<QString, std::shared_ptr<ArchiveSession>> m_sessions;
    quint64 m_tick = 0;

    QMutex m_dataMutex;
    QCache<QString, CachedEntryPayload> m_dataCache;
};

} // namespace

namespace ArchiveVfs {

bool isArchiveFile(const QString &pathOrName) {
    return archiveKindForPath(pathOrName) != ArchiveKind::None;
}

bool isArchiveEntryPath(const QString &path) {
    return path.contains(kEntrySeparator);
}

QString makeEntryPath(const QString &archivePath, const QString &entryPath) {
    return normalizeArchivePath(archivePath) + kEntrySeparator + normalizeInnerPath(entryPath);
}

std::optional<ArchiveEntryRef> splitEntryPath(const QString &virtualPath) {
    const qsizetype sep = virtualPath.indexOf(kEntrySeparator);
    if (sep <= 0 || sep + 1 >= virtualPath.size())
        return std::nullopt;
    ArchiveEntryRef ref;
    ref.archivePath = normalizeArchivePath(virtualPath.left(sep));
    ref.entryPath = normalizeInnerPath(virtualPath.mid(sep + 1));
    if (ref.archivePath.isEmpty() || ref.entryPath.isEmpty())
        return std::nullopt;
    return ref;
}

QString fileName(const QString &path) {
    if (auto ref = splitEntryPath(path)) {
        const qsizetype slash = ref->entryPath.lastIndexOf(u'/');
        return slash >= 0 ? ref->entryPath.mid(slash + 1) : ref->entryPath;
    }
    return QFileInfo(path).fileName();
}

QString baseName(const QString &path) {
    const QString name = fileName(path);
    const qsizetype dot = name.indexOf(u'.');
    return dot > 0 ? name.left(dot) : name;
}

QString suffix(const QString &path) {
    const QString name = fileName(path);
    const qsizetype dot = name.lastIndexOf(u'.');
    return dot >= 0 ? name.mid(dot + 1) : QString();
}

QString parentDirectory(const QString &path) {
    if (auto ref = splitEntryPath(path))
        return ref->archivePath;
    return QFileInfo(path).absolutePath();
}

QString displayPath(const QString &path) {
    if (auto ref = splitEntryPath(path)) {
        return QDir::toNativeSeparators(ref->archivePath) + QStringLiteral(" -> ") + ref->entryPath;
    }
    return QDir::toNativeSeparators(path);
}

bool isSupportedInnerFile(const QString &entryPath) {
    const QString normalized = normalizeInnerPath(entryPath);
    if (isHiddenOrJunkEntry(normalized))
        return false;
    const qsizetype dot = normalized.lastIndexOf(u'.');
    if (dot < 0)
        return false;
    const QString ext = normalized.mid(dot + 1).toLower();
    return allowedInnerExtensions().contains(ext);
}

QVector<ArchiveEntryMeta> listEntries(const QString &archivePath, bool *ok) {
    QVector<ArchiveEntryMeta> result;
    const auto session = ArchiveSessionPool::instance().acquireSession(archivePath);
    if (!session || !session->valid) {
        if (ok) *ok = false;
        return result;
    }
    QMutexLocker locker(&session->mutex);
    result.reserve(session->entries.size());
    for (const auto &rec : session->entries)
        result.push_back(rec.meta);
    if (ok) *ok = true;
    return result;
}

bool hasReadableEntries(const QString &archivePath) {
    if (!isArchiveFile(archivePath))
        return false;
    bool ok = false;
    (void)listEntries(archivePath, &ok);
    return ok;
}

bool readEntryData(const QString &virtualPath, QByteArray &outData, quint64 maxBytes) {
    outData.clear();
    const auto ref = splitEntryPath(virtualPath);
    if (!ref)
        return false;

    const auto session = ArchiveSessionPool::instance().acquireSession(ref->archivePath);
    if (!session || !session->valid)
        return false;

    const QString cacheKey = archiveLookupKey(ref->archivePath) + kEntrySeparator + ref->entryPath.toCaseFolded();
    if (ArchiveSessionPool::instance().tryReadCachedData(
            cacheKey, session->archiveSize, session->archiveMtime, outData)) {
        if (static_cast<quint64>(outData.size()) <= maxBytes)
            return true;
        outData.clear();
        return false;
    }

    QMutexLocker locker(&session->mutex);
    const auto it = session->entryLookup.constFind(ref->entryPath.toCaseFolded());
    if (it == session->entryLookup.constEnd())
        return false;

    const auto &rec = session->entries.at(*it);
    if (!session->extract(rec, maxBytes, outData))
        return false;

    ArchiveSessionPool::instance().storeCachedData(
        cacheKey, session->archiveSize, session->archiveMtime, outData);
    return true;
}

std::optional<ArchiveEntryMeta> entryMeta(const QString &virtualPath) {
    const auto ref = splitEntryPath(virtualPath);
    if (!ref)
        return std::nullopt;
    const auto session = ArchiveSessionPool::instance().acquireSession(ref->archivePath);
    if (!session || !session->valid)
        return std::nullopt;
    QMutexLocker locker(&session->mutex);
    const auto it = session->entryLookup.constFind(ref->entryPath.toCaseFolded());
    if (it == session->entryLookup.constEnd())
        return std::nullopt;
    return session->entries.at(*it).meta;
}

QDateTime archiveLastModified(const QString &virtualPath) {
    const auto ref = splitEntryPath(virtualPath);
    if (!ref)
        return QFileInfo(virtualPath).lastModified();
    return QFileInfo(ref->archivePath).lastModified();
}

void invalidateArchive(const QString &archivePath) {
    ArchiveSessionPool::instance().invalidate(archivePath);
}

} // namespace ArchiveVfs
