#include "imageanimated.h"
#include "utils/archivevfs.h"
#include <QBuffer>
#include <QImageReader>
#include <time.h>

ImageAnimated::ImageAnimated(QString _path)
    : Image(_path)
{
    mSize.setWidth(0);
    mSize.setHeight(0);
    load();
}

ImageAnimated::ImageAnimated(std::unique_ptr<DocumentInfo> _info)
    : Image(std::move(_info))
{
    mSize.setWidth(0);
    mSize.setHeight(0);
    load();
}

ImageAnimated::~ImageAnimated() {
}

void ImageAnimated::load() {
    if(isLoaded())
        return;
    const QByteArray fmt = mDocInfo->format().toLatin1();
    if (mDocInfo->isArchiveEntry()) {
        if (!ArchiveVfs::readEntryData(mPath, mArchiveData)) {
            mSize = QSize(0, 0);
            mFrameCount = 0;
            mLoaded = true;
            return;
        }
        QBuffer buffer(&mArchiveData);
        if (buffer.open(QIODevice::ReadOnly)) {
            QImageReader reader(&buffer, fmt);
            if (reader.canRead()) {
                mSize = reader.size();
                mFrameCount = reader.imageCount();
            } else {
                mSize = QSize(0, 0);
                mFrameCount = 0;
            }
        }
    } else {
        QImageReader reader(mPath, fmt);
        if(reader.canRead()) {
            mSize = reader.size();
            mFrameCount = reader.imageCount();
        } else {
            mSize = QSize(0, 0);
            mFrameCount = 0;
        }
    }
    mLoaded = true;
}

int ImageAnimated::frameCount() const {
    return mFrameCount;
}

const QByteArray &ImageAnimated::archiveData() const noexcept {
    return mArchiveData;
}

std::shared_ptr<const QImage> ImageAnimated::getImage() {
    auto img = std::make_shared<QImage>();
    if (!mArchiveData.isEmpty()) {
        img->loadFromData(mArchiveData, mDocInfo->format().toLatin1().constData());
    } else {
        img->load(mPath, mDocInfo->format().toLatin1().constData());
    }
    return img;
}

std::shared_ptr<const QImage> ImageAnimated::getDisplayImage() {
    return getImage();
}



int ImageAnimated::height() {
    return mSize.height();
}

int ImageAnimated::width() {
    return mSize.width();
}

QSize ImageAnimated::size() {
    return mSize;
}
