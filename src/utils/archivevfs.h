#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QVector>

#include <cstdint>
#include <filesystem>
#include <optional>

// Virtual filesystem helpers for browsing and decoding images directly inside
// compressed archives (.zip, .cbz, .7z, .cb7, .rar, .cbr) without extracting
// them to temporary files on disk.
//
// Virtual entry paths use '|' as the separator between the outer archive file
// path and the normalized internal entry path:
//     C:/Comics/vol1.cbz|chapter1/001.jpg
// '|' is illegal in Windows filenames, so it cannot collide with OS paths.
namespace ArchiveVfs {

inline constexpr QChar kEntrySeparator = u'|';
inline constexpr quint64 kDefaultMaxEntryBytes = 256ULL * 1024ULL * 1024ULL;

struct ArchiveEntryRef {
    QString archivePath;
    QString entryPath;
};

struct ArchiveEntryMeta {
    QString virtualPath;
    QString entryPath;
    QString fileName;
    quint64 uncompressedSize = 0;
    std::filesystem::file_time_type modifyTime{};
};

// Returns true if pathOrName has a supported archive extension
// (zip, cbz, 7z, cb7, rar, cbr).
[[nodiscard]] bool isArchiveFile(const QString &pathOrName);

// Returns true if path represents an entry inside an archive (contains '|').
[[nodiscard]] bool isArchiveEntryPath(const QString &path);

// Normalizes an archive path and internal entry path into a virtual entry path.
[[nodiscard]] QString makeEntryPath(const QString &archivePath, const QString &entryPath);

// Splits a virtual entry path into {archivePath, entryPath}.
[[nodiscard]] std::optional<ArchiveEntryRef> splitEntryPath(const QString &virtualPath);

// Path helpers that work uniformly for both normal OS paths and virtual archive paths.
[[nodiscard]] QString fileName(const QString &path);
[[nodiscard]] QString baseName(const QString &path);
[[nodiscard]] QString suffix(const QString &path);
[[nodiscard]] QString parentDirectory(const QString &path);
[[nodiscard]] QString displayPath(const QString &path);

// Returns true if entryPath inside an archive is a supported image/document
// format and not a hidden/junk/traversal path.
[[nodiscard]] bool isSupportedInnerFile(const QString &entryPath);

// Lists all readable image entries inside archivePath using a pooled/cached
// archive session. Returns an empty vector if the archive cannot be opened.
[[nodiscard]] QVector<ArchiveEntryMeta> listEntries(const QString &archivePath, bool *ok = nullptr);

// Returns true if archivePath exists and contains at least one readable image entry.
[[nodiscard]] bool hasReadableEntries(const QString &archivePath);

// Extracts the entry identified by virtualPath into outData.
[[nodiscard]] bool readEntryData(const QString &virtualPath,
                                 QByteArray &outData,
                                 quint64 maxBytes = kDefaultMaxEntryBytes);

// Looks up metadata for a virtual archive entry without extracting its payload.
[[nodiscard]] std::optional<ArchiveEntryMeta> entryMeta(const QString &virtualPath);

// Returns the outer archive's lastModified() timestamp for a virtual entry path.
[[nodiscard]] QDateTime archiveLastModified(const QString &virtualPath);

// Invalidates any cached sessions/data for archivePath (e.g. if modified externally).
void invalidateArchive(const QString &archivePath);

} // namespace ArchiveVfs
