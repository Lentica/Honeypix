#include "documentinfo.h"
#include "settings.h"
#include "components/comfymetadata/comfyksamplerparser.h"
#include "utils/archivevfs.h"

#include <QBuffer>
#include <QtEndian>

#include <array>
#include <memory>
#include <string_view>
#include <utility>

#ifdef USE_EXIV2
// exiv2/config.h disables C4996 and C4251 without restoring them; keep that
// out of the rest of this translation unit.
#pragma warning(push)
#include <exiv2/basicio.hpp>
#include <exiv2/error.hpp>
#include <exiv2/exif.hpp>
#include <exiv2/image.hpp>
#pragma warning(pop)
#endif

namespace {
constexpr int kRiffHeaderSizeBytes = 12;
constexpr int kWebpChunkSizeFieldBytes = 4;
constexpr std::size_t kWebpFeatureFlagsSizeBytes = 1;
constexpr std::string_view kWebpExtendedChunkType = "VP8X";
constexpr std::string_view kAnimatedAvifFileType = "ftypavis";
constexpr unsigned char kWebpAnimationFlag = 1U << 1;
constexpr qint64 kPngSignatureSizeBytes = 8;
constexpr qint64 kPngChunkHeaderSizeBytes = 8;
constexpr qint64 kPngChunkCrcSizeBytes = 4;

template<std::size_t Size>
bool readExact(QDataStream &stream, std::array<char, Size> &buffer) {
    const auto byteCount = static_cast<int>(buffer.size());
    return stream.readRawData(buffer.data(), byteCount) == byteCount;
}
}

DocumentInfo::DocumentInfo(QString path)
    : mDocumentType(DocumentType::NONE),
      mOrientation(0),
      mFormat(""),
      exifLoaded(false),
      generationInfoLoaded(false)
{
    if (ArchiveVfs::isArchiveEntryPath(path)) {
        const auto meta = ArchiveVfs::entryMeta(path);
        if (!meta) {
            qWarning() << "FileInfo: cannot open archive entry:" << path;
            return;
        }
        mVirtualPath = meta->virtualPath;
        mArchiveEntrySize = static_cast<qint64>(meta->uncompressedSize);
        detectFormat();
        return;
    }

    fileInfo.setFile(path);
    if(!fileInfo.isFile()) {
        qWarning() << "FileInfo: cannot open: " << path;
        return;
    }
    detectFormat();
}

DocumentInfo::~DocumentInfo() {
}

// ##############################################################
// ####################### PUBLIC METHODS #######################
// ##############################################################

bool DocumentInfo::isArchiveEntry() const {
    return !mVirtualPath.isEmpty();
}

QString DocumentInfo::directoryPath() const {
    if (isArchiveEntry())
        return ArchiveVfs::parentDirectory(mVirtualPath);
    return fileInfo.absolutePath();
}

QString DocumentInfo::filePath() const {
    if (isArchiveEntry())
        return mVirtualPath;
    return fileInfo.absoluteFilePath();
}

QString DocumentInfo::fileName() const {
    if (isArchiveEntry())
        return ArchiveVfs::fileName(mVirtualPath);
    return fileInfo.fileName();
}

QString DocumentInfo::baseName() const {
    if (isArchiveEntry())
        return ArchiveVfs::baseName(mVirtualPath);
    return fileInfo.baseName();
}

// bytes
qint64 DocumentInfo::fileSize() const {
    if (isArchiveEntry())
        return mArchiveEntrySize;
    return fileInfo.size();
}

DocumentType DocumentInfo::type() const {
    return mDocumentType;
}

QMimeType DocumentInfo::mimeType() const {
    return mMimeType;
}

QString DocumentInfo::format() const {
    return mFormat;
}

QDateTime DocumentInfo::lastModified() const {
    if (isArchiveEntry())
        return ArchiveVfs::archiveLastModified(mVirtualPath);
    return fileInfo.lastModified();
}

// For cases like orientation / even mimetype change we just reload
// Image from scratch, so don`t bother handling it here
void DocumentInfo::refresh() {
    if (!isArchiveEntry())
        fileInfo.refresh();
}

int DocumentInfo::exifOrientation() const {
    return mOrientation;
}

// ##############################################################
// ####################### PRIVATE METHODS ######################
// ##############################################################
void DocumentInfo::detectFormat() {
    if(mDocumentType != DocumentType::NONE)
        return;
    static QMimeDatabase mimeDb;
    QByteArray archiveBytes;
    const QByteArray *archivePtr = nullptr;

    if (isArchiveEntry()) {
        QMimeType fastMime = mimeDb.mimeTypeForFile(fileName(), QMimeDatabase::MatchExtension);
        if (fastMime.name().startsWith(QLatin1String("video/"))) {
            mDocumentType = DocumentType::NONE;
            return;
        }
        if (!ArchiveVfs::readEntryData(mVirtualPath, archiveBytes) || archiveBytes.isEmpty()) {
            mDocumentType = DocumentType::NONE;
            return;
        }
        archivePtr = &archiveBytes;
        mMimeType = mimeDb.mimeTypeForData(archiveBytes);
    } else {
        // Fast check by extension first to bail out on videos
        QMimeType fastMime = mimeDb.mimeTypeForFile(fileInfo.filePath(), QMimeDatabase::MatchExtension);
        if(fastMime.name().startsWith(QLatin1String("video/"))) {
            mDocumentType = DocumentType::NONE;
            return;
        }

        mMimeType = mimeDb.mimeTypeForFile(fileInfo.filePath(), QMimeDatabase::MatchContent);
    }
    auto mimeName = mMimeType.name().toUtf8();
    auto suffix = (isArchiveEntry() ? ArchiveVfs::suffix(mVirtualPath) : fileInfo.suffix()).toLower().toUtf8();
    if(suffix == "blend" && !isArchiveEntry()) {
        mFormat = "blend";
        mDocumentType = DocumentType::STATIC;
        exifLoaded = true; // Blender files have no Exiv2 metadata path.
    } else if((suffix == "ttf" || suffix == "otf" || suffix == "ttc") && !isArchiveEntry()) {
        mFormat = "font";
        mDocumentType = DocumentType::STATIC;
        exifLoaded = true; // Font files have no Exiv2 metadata path.
    } else if(!isArchiveEntry() && (suffix == "cbz" || suffix == "zip")) {
        // CBZ and ZIP use the same image-archive handler. Recognize them only
        // by explicit extension and only if they contain at least one readable image.
        QImageReader reader(fileInfo.filePath(), suffix);
        if(reader.canRead()) {
            mFormat = QString::fromLatin1(suffix);
            mDocumentType = DocumentType::STATIC;
            exifLoaded = true;
        } else {
            mDocumentType = DocumentType::NONE;
        }
    } else if(!isArchiveEntry() && (suffix == "7z" || suffix == "cb7")) {
        // 7z and CB7 use the same image-archive handler. Recognize them only
        // by explicit extension and only if they contain at least one readable image.
        QImageReader reader(fileInfo.filePath(), suffix);
        if(reader.canRead()) {
            mFormat = QString::fromLatin1(suffix);
            mDocumentType = DocumentType::STATIC;
            exifLoaded = true;
        } else {
            mDocumentType = DocumentType::NONE;
        }
    } else if(!isArchiveEntry() && (suffix == "rar" || suffix == "cbr")) {
        // RAR and CBR use the same image-archive handler. Recognize them only
        // by explicit extension and only if they contain at least one readable image.
        QImageReader reader(fileInfo.filePath(), suffix);
        if(reader.canRead()) {
            mFormat = QString::fromLatin1(suffix);
            mDocumentType = DocumentType::STATIC;
            exifLoaded = true;
        } else {
            mDocumentType = DocumentType::NONE;
        }
    } else if(mimeName == "image/jpeg") {
        mFormat = "jpg";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/png") {
        if(QImageReader::supportedImageFormats().contains("apng") && detectAPNG(archivePtr)) {
            mFormat = "apng";
            mDocumentType = DocumentType::ANIMATED;
        } else {
            mFormat = "png";
            mDocumentType = DocumentType::STATIC;
        }
    } else if(mimeName == "image/gif") {
        mFormat = "gif";
        mDocumentType = DocumentType::ANIMATED;
    } else if(mimeName == "image/webp" || (mimeName == "audio/x-riff" && suffix == "webp")) {
        mFormat = "webp";
        mDocumentType = detectAnimatedWebP(archivePtr) ? DocumentType::ANIMATED : DocumentType::STATIC;
    } else if(mimeName == "image/jxl") {
        mFormat = "jxl";
        mDocumentType = detectAnimatedJxl(archivePtr) ? DocumentType::ANIMATED : DocumentType::STATIC;
    } else if(mimeName == "image/avif" || suffix == "avif" || suffix == "avifs") {
        mFormat = "avif";
        mDocumentType = detectAnimatedAvif(archivePtr) ? DocumentType::ANIMATED : DocumentType::STATIC;
    } else if(mimeName == "image/heif" || mimeName == "image/heic" || suffix == "heif" || suffix == "heic") {
        mFormat = "heif";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/bmp") {
        mFormat = "bmp";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/svg+xml" || suffix == "svg") {
        mFormat = "svg";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/vnd.radiance" || suffix == "hdr") {
        mFormat = "hdr";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/x-exr" || suffix == "exr") {
        mFormat = "exr";
        mDocumentType = DocumentType::STATIC;
    } else if(!isArchiveEntry() && (suffix == "djvu" || suffix == "djv" || mimeName == "image/vnd.djvu" || mimeName == "image/x-djvu")) {
        mFormat = "djvu";
        mDocumentType = DocumentType::STATIC;
        exifLoaded = true;
    } else if(mimeName == "application/pdf" || suffix == "pdf" || suffix == "ai" || mimeName == "application/illustrator") {
        mFormat = "pdf";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/x-tga" || mimeName == "image/x-targa" || suffix == "tga") {
        mFormat = "tga";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "application/x-krita" || suffix == "kra") {
        mFormat = "kra";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/openraster" || suffix == "ora") {
        mFormat = "ora";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/vnd.ms-photo" || mimeName == "image/jxr" || suffix == "jxr" || suffix == "hdp" || suffix == "wdp") {
        mFormat = "jxr";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/x-qoi" || suffix == "qoi") {
        mFormat = "qoi";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/x-dds" || mimeName == "image/dds" || mimeName == "image/vnd-ms.dds" || suffix == "dds") {
        mFormat = "dds";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/jp2" || mimeName == "image/jpx" || mimeName == "image/jpm" || suffix == "jp2" || suffix == "j2k" || suffix == "jpf" || suffix == "jpx" || suffix == "jpc") {
        mFormat = "jp2";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName == "image/jph" || suffix == "jph") {
        mFormat = "jph";
        mDocumentType = DocumentType::STATIC;
    } else if(mimeName.startsWith("image/x-") || suffix == "arw" || suffix == "cr2" || suffix == "nef" || suffix == "dng" || suffix == "raf") {
        // RAW formats
        mFormat = "raw";
        mDocumentType = DocumentType::STATIC;
    } else if(QImageReader::supportedMimeTypes().contains(mimeName)) {
        mFormat = mMimeType.preferredSuffix();
        mDocumentType = DocumentType::STATIC;
    } else {
        // unknown file type; skip
        mDocumentType = DocumentType::NONE;
    }
    if(mDocumentType != DocumentType::NONE)
        loadExifOrientation(archivePtr);
}

inline
// An APNG has an acTL chunk in front of its image data. The chunk headers
// are walked up to the first IDAT, since a large iCCP or text chunk can come
// before acTL.
bool DocumentInfo::detectAPNG(const QByteArray *archiveBytes) {
    QFile file;
    QBuffer buffer;
    QIODevice *dev = nullptr;
    if (archiveBytes) {
        buffer.setBuffer(const_cast<QByteArray *>(archiveBytes));
        if (!buffer.open(QIODevice::ReadOnly))
            return false;
        dev = &buffer;
    } else {
        file.setFileName(fileInfo.filePath());
        if (!file.open(QFile::ReadOnly))
            return false;
        dev = &file;
    }
    qint64 chunkPos = kPngSignatureSizeBytes;
    std::array<char, kPngChunkHeaderSizeBytes> header{};
    while(dev->seek(chunkPos) && dev->read(header.data(), kPngChunkHeaderSizeBytes) == kPngChunkHeaderSizeBytes) {
        const std::string_view type(header.data() + 4, 4);
        if(type == "acTL")
            return true;
        if(type == "IDAT" || type == "IEND")
            return false;
        chunkPos += kPngChunkHeaderSizeBytes + kPngChunkCrcSizeBytes + qFromBigEndian<quint32>(header.data());
    }
    return false;
}

bool DocumentInfo::detectAnimatedWebP(const QByteArray *archiveBytes) {
    QFile file;
    QBuffer buffer;
    QIODevice *dev = nullptr;
    if (archiveBytes) {
        buffer.setBuffer(const_cast<QByteArray *>(archiveBytes));
        if (!buffer.open(QIODevice::ReadOnly))
            return false;
        dev = &buffer;
    } else {
        file.setFileName(fileInfo.filePath());
        if (!file.open(QFile::ReadOnly))
            return false;
        dev = &file;
    }

    QDataStream in(dev);
    if(in.skipRawData(kRiffHeaderSizeBytes) != kRiffHeaderSizeBytes)
        return false;

    std::array<char, kWebpExtendedChunkType.size()> chunkType{};
    if(!readExact(in, chunkType) ||
       std::string_view(chunkType.data(), chunkType.size()) != kWebpExtendedChunkType)
        return false;

    if(in.skipRawData(kWebpChunkSizeFieldBytes) != kWebpChunkSizeFieldBytes)
        return false;

    std::array<char, kWebpFeatureFlagsSizeBytes> featureFlags{};
    if(!readExact(in, featureFlags))
        return false;

    return (static_cast<unsigned char>(featureFlags.front()) & kWebpAnimationFlag) != 0;
}

bool DocumentInfo::detectAnimatedJxl(const QByteArray *archiveBytes) {
    if (archiveBytes) {
        QBuffer buffer(const_cast<QByteArray *>(archiveBytes));
        if (!buffer.open(QIODevice::ReadOnly))
            return false;
        QImageReader r(&buffer, "jxl");
        return r.supportsAnimation();
    }
    QImageReader r(fileInfo.filePath(), "jxl");
    return r.supportsAnimation();
}

bool DocumentInfo::detectAnimatedAvif(const QByteArray *archiveBytes) {
    QFile file;
    QBuffer buffer;
    QIODevice *dev = nullptr;
    if (archiveBytes) {
        buffer.setBuffer(const_cast<QByteArray *>(archiveBytes));
        if (!buffer.open(QIODevice::ReadOnly))
            return false;
        dev = &buffer;
    } else {
        file.setFileName(fileInfo.filePath());
        if (!file.open(QFile::ReadOnly))
            return false;
        dev = &file;
    }

    QDataStream in(dev);
    constexpr int kBoxSizeFieldBytes = 4;
    if(in.skipRawData(kBoxSizeFieldBytes) != kBoxSizeFieldBytes)
        return false;

    std::array<char, kAnimatedAvifFileType.size()> fileType{};
    return readExact(in, fileType) &&
           std::string_view(fileType.data(), fileType.size()) == kAnimatedAvifFileType;
}

void DocumentInfo::loadExifTags() {
    if (exifLoaded)
        return;

    // Formats supported by the application but either completely unknown 
    // to Exiv2 or having zero metadata support. Bypassing them avoids 
    // first-chance exceptions during debugging sessions.
    static const QStringList unsupportedByExiv2 = {
        "gif", "bmp", "svg", "hdr", "exr", "pdf", "djvu",
        "tga", "kra", "ora", "jxr", "qoi", "dds",
        "ai"
    };

    // Skip Exiv2 processing for unsupported image and document types
    if (unsupportedByExiv2.contains(mFormat)) {
        exifLoaded = true;
        return;
    }

    exifLoaded = true;
    exifTags.clear();

#ifdef USE_EXIV2
    try {
        QFile exifFile;
        QByteArray archiveExifBytes;
        const uchar *dataPtr = nullptr;
        size_t dataSize = 0;

        if (isArchiveEntry()) {
            if (!ArchiveVfs::readEntryData(mVirtualPath, archiveExifBytes) || archiveExifBytes.isEmpty())
                return;
            dataPtr = reinterpret_cast<const uchar *>(archiveExifBytes.constData());
            dataSize = static_cast<size_t>(archiveExifBytes.size());
        } else {
            exifFile.setFileName(fileInfo.filePath());
            if (!exifFile.open(QFile::ReadOnly)) {
                qWarning() << "DocumentInfo: failed to open file for EXIF read:"
                           << fileInfo.filePath() << exifFile.errorString();
                return;
            }

            const qint64 fileSize = exifFile.size();
            if (fileSize <= 0) {
                qWarning() << "DocumentInfo: cannot read EXIF from an empty file:"
                           << fileInfo.filePath();
                return;
            }

            const uchar *mappedFile = exifFile.map(0, fileSize);
            if (!mappedFile) {
                qWarning() << "DocumentInfo: failed to map file for EXIF read:"
                           << fileInfo.filePath() << exifFile.errorString();
                return;
            }
            dataPtr = mappedFile;
            dataSize = static_cast<size_t>(fileSize);
        }

        // MemIo keeps a non-owning view, so exifFile/archiveExifBytes must outlive the Exiv2 image.
        Exiv2::BasicIo::UniquePtr exifIo = std::make_unique<Exiv2::MemIo>(
            reinterpret_cast<const Exiv2::byte*>(dataPtr),
            dataSize);
        std::unique_ptr<Exiv2::Image> image = Exiv2::ImageFactory::open(std::move(exifIo));
        if (!image) {
            qWarning() << "DocumentInfo: Exiv2 could not identify the file:"
                       << fileInfo.filePath();
            return;
        }

        image->readMetadata();
        Exiv2::ExifData &exifData = image->exifData();
        if (exifData.empty())
            return;

        Exiv2::ExifKey make("Exif.Image.Make");
        Exiv2::ExifKey model("Exif.Image.Model");
        Exiv2::ExifKey dateTime("Exif.Image.DateTime");
        Exiv2::ExifKey exposureTime("Exif.Photo.ExposureTime");
        Exiv2::ExifKey fnumber("Exif.Photo.FNumber");
        Exiv2::ExifKey isoSpeedRatings("Exif.Photo.ISOSpeedRatings");
        Exiv2::ExifKey flash("Exif.Photo.Flash");
        Exiv2::ExifKey focalLength("Exif.Photo.FocalLength");
        Exiv2::ExifKey userComment("Exif.Photo.UserComment");

        Exiv2::ExifData::const_iterator it;

        it = exifData.findKey(make);
        if (it != exifData.end())
            exifTags.insert(QObject::tr("Make"), QString::fromStdString(it->value().toString()));

        it = exifData.findKey(model);
        if (it != exifData.end())
            exifTags.insert(QObject::tr("Model"), QString::fromStdString(it->value().toString()));

        it = exifData.findKey(dateTime);
        if (it != exifData.end())
            exifTags.insert(QObject::tr("Date/Time"), QString::fromStdString(it->value().toString()));

        it = exifData.findKey(exposureTime);
        if (it != exifData.end()) {
            Exiv2::Rational r = it->toRational();
            if (r.first < r.second) {
                qreal exp = round(static_cast<qreal>(r.second) / r.first);
                exifTags.insert(QObject::tr("ExposureTime"), "1/" + QString::number(exp) + QObject::tr(" sec"));
            } else {
                qreal exp = round(static_cast<qreal>(r.first) / r.second);
                exifTags.insert(QObject::tr("ExposureTime"), QString::number(exp) + QObject::tr(" sec"));
            }
        }

        it = exifData.findKey(fnumber);
        if (it != exifData.end()) {
            Exiv2::Rational r = it->toRational();
            qreal fn = static_cast<qreal>(r.first) / r.second;
            exifTags.insert(QObject::tr("F Number"), "f/" + QString::number(fn, 'g', 3));
        }

        it = exifData.findKey(isoSpeedRatings);
        if (it != exifData.end())
            exifTags.insert(QObject::tr("ISO Speed ratings"), QString::fromStdString(it->value().toString()));

        it = exifData.findKey(flash);
        if (it != exifData.end())
            exifTags.insert(QObject::tr("Flash"), QString::fromStdString(it->value().toString()));

        it = exifData.findKey(focalLength);
        if (it != exifData.end()) {
            Exiv2::Rational r = it->toRational();
            qreal fn = static_cast<qreal>(r.first) / r.second;
            exifTags.insert(QObject::tr("Focal Length"), QString::number(fn, 'g', 3) + QObject::tr(" mm"));
        }

        it = exifData.findKey(userComment);
        if (it != exifData.end()) {
            auto comment = QString::fromStdString(it->value().toString());
            if (comment.startsWith(QLatin1String("charset=")))
                comment.remove(0, comment.indexOf(QLatin1Char(' ')) + 1);
            exifTags.insert(QObject::tr("UserComment"), comment);
        }
    }
    catch (Exiv2::Error& e) {
        qWarning() << "Caught Exiv2 exception:\n" << e.what() << "\n";
        return;
    }
#endif  // USE_EXIV2
}

QMap<QString, QString> DocumentInfo::getExifTags() {
    if(!exifLoaded)
        loadExifTags();
    return exifTags;
}

void DocumentInfo::loadGenerationInfo() {
    if (generationInfoLoaded)
        return;
    generationInfoLoaded = true;
    generationInfo.clear();

    // ComfyUI writes its generation graph into PNG tEXt/zTXt chunks; other
    // formats never carry this data, so skip the parse attempt entirely.
    if (mFormat != "png" && mFormat != "apng")
        return;

    std::expected<KSamplerInfo, ComfyParseError> result =
        std::unexpected(ComfyParseError{ComfyParseFailureKind::NoMetadata, {}});
    if (isArchiveEntry()) {
        QByteArray pngBytes;
        if (!ArchiveVfs::readEntryData(mVirtualPath, pngBytes))
            return;
        result = ComfyKSamplerParser::parseFromPngData(pngBytes);
    } else {
        result = ComfyKSamplerParser::parseFromPng(filePath());
    }
    if (!result) {
        // Most PNGs are not ComfyUI images; logFailure keeps those silent and
        // warns only about metadata that is present but could not be read.
        ComfyKSamplerParser::logFailure(filePath(), result.error());
        return;
    }

    const KSamplerInfo &info = *result;

    // Fixed display order: Checkpoint, CLIP, VAE, Sampler, Scheduler, Seed,
    // CFG, Denoise, Steps, LoRA. QList<QPair<>> (unlike QMap) preserves this
    // insertion order all the way through to the UI.
    if (!info.modelName.isEmpty())
        generationInfo.append({ QObject::tr("Checkpoint"), info.modelName });
    if (!info.clipName.isEmpty())
        generationInfo.append({ QObject::tr("CLIP"), info.clipName });
    if (!info.vaeName.isEmpty())
        generationInfo.append({ QObject::tr("VAE"), info.vaeName });
    if (!info.samplerName.isEmpty())
        generationInfo.append({ QObject::tr("Sampler"), info.samplerName });
    if (!info.scheduler.isEmpty())
        generationInfo.append({ QObject::tr("Scheduler"), info.scheduler });
    generationInfo.append({ QObject::tr("Seed"), QString::number(info.seed) });
    generationInfo.append({ QObject::tr("CFG"), QString::number(info.cfg, 'g', 4) });
    generationInfo.append({ QObject::tr("Denoise"), QString::number(info.denoise, 'g', 4) });
    generationInfo.append({ QObject::tr("Steps"), QString::number(info.steps) });
    if (!info.loraNames.isEmpty())
        generationInfo.append({ QObject::tr("LoRA"), info.loraNames.join(QStringLiteral(", ")) });
    if (!info.positivePrompt.isEmpty())
        generationInfo.append({ QObject::tr("Prompt"), info.positivePrompt });
}

QList<QPair<QString, QString>> DocumentInfo::getGenerationInfo() {
    if (!generationInfoLoaded)
        loadGenerationInfo();
    return generationInfo;
}

void DocumentInfo::loadExifOrientation(const QByteArray *archiveBytes) {
    if(mDocumentType == DocumentType::NONE)
        return;

    QByteArray loadedBytes;
    QBuffer buffer;
    QImageReader reader;

    if (isArchiveEntry()) {
        if (!archiveBytes) {
            if (!ArchiveVfs::readEntryData(mVirtualPath, loadedBytes))
                return;
            archiveBytes = &loadedBytes;
        }
        buffer.setBuffer(const_cast<QByteArray *>(archiveBytes));
        if (!buffer.open(QIODevice::ReadOnly))
            return;
        reader.setDevice(&buffer);
    } else {
        reader.setFileName(filePath());
    }

    if(!mFormat.isEmpty())
        reader.setFormat(mFormat.toLatin1());

    if(reader.canRead())
        mOrientation = static_cast<int>(reader.transformation());
}
