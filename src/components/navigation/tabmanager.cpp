#include "tabmanager.h"

#include <QDir>
#include <QFileInfo>
#include <QVariantMap>

#include <algorithm>

TabManager::TabManager(QObject *parent) : QObject(parent) {
    mSessions.append(TabSession{});
    rebuild();
}

int TabManager::count() const {
    return static_cast<int>(mSessions.size());
}

int TabManager::activeIndex() const {
    return mActive;
}

const QVariantList &TabManager::tabs() const {
    return mTabs;
}

bool TabManager::canGoBack() const {
    return mSessions.at(mActive).history.canGoBack();
}

bool TabManager::canGoForward() const {
    return mSessions.at(mActive).history.canGoForward();
}

TabSession &TabManager::active() {
    return mSessions[mActive];
}

const TabSession &TabManager::active() const {
    return mSessions[mActive];
}

void TabManager::rebuild() {
    mTabs.clear();
    for (int i = 0; i < mSessions.size(); ++i) {
        const QString &path = mSessions.at(i).directoryPath;
        QVariantMap entry;
        // The folder or archive name; the strip shows its own label for an
        // empty title (a tab that has not been navigated). A drive root has
        // no file name, so it shows the drive itself ("C:\").
        QString title;
        if (!path.isEmpty()) {
            QDir dir(path);
            title = dir.isRoot() ? QDir::toNativeSeparators(dir.absolutePath())
                                 : QFileInfo(path).fileName();
        }
        entry.insert(QStringLiteral("title"), title);
        entry.insert(QStringLiteral("path"), path);
        entry.insert(QStringLiteral("active"), i == mActive);
        mTabs.append(entry);
    }
}

void TabManager::setActiveIndex(int index, bool loadTheSession) {
    const int clamped = std::clamp(index, 0, count() - 1);
    if (clamped == mActive)
        return;
    emit activeAboutToChange();
    mActive = clamped;
    rebuild();
    emit activeIndexChanged();
    emit changed();
    emit navigationChanged();
    if (loadTheSession)
        emit activeChanged(mActive);
}

void TabManager::activate(int index) {
    setActiveIndex(index, true);
}

int TabManager::addTabAfter(int index) {
    TabSession session;
    session.directoryPath = active().directoryPath;
    session.viewMode = active().viewMode;
    return addSession(session, index);
}

TabSession *TabManager::sessionAt(int index) {
    if (index < 0 || index >= mSessions.size())
        return nullptr;
    return &mSessions[index];
}

int TabManager::addTabAt(const QString &path, const QString &filePath,
                         std::optional<ViewMode> viewMode) {
    TabSession session;
    session.directoryPath = path;
    if (viewMode) {
        // The caller knows what the tab shows (a folder or an archive as a
        // grid); a filePath only adds the image to select there.
        session.viewMode = *viewMode;
        session.currentFilePath = filePath;
    } else if (filePath.isEmpty()) {
        session.viewMode = active().viewMode;
    } else {
        // An image of that folder: the new tab opens it in the document view.
        session.currentFilePath = filePath;
        session.viewMode = MODE_DOCUMENT;
    }
    // Background tab: it becomes active only when the user picks it.
    const int pos = mActive + 1;
    mSessions.insert(pos, session);
    rebuild();
    emit changed();
    return pos;
}

void TabManager::sessionChanged() {
    rebuild();
    emit changed();
    emit navigationChanged();
}

void TabManager::rememberClosed(const TabSession &session, int index) {
    mClosedTabs.append(ClosedTab{.session = session, .index = index});
    while (mClosedTabs.size() > kMaxClosedTabs)
        mClosedTabs.removeFirst();
}

void TabManager::reopenClosed() {
    if (mClosedTabs.isEmpty())
        return;
    const ClosedTab closed = mClosedTabs.takeLast();
    // The old position may no longer exist; append at the end then.
    const int pos = std::clamp(closed.index, 0, count());
    emit activeAboutToChange();
    mSessions.insert(pos, closed.session);
    mActive = pos;
    rebuild();
    emit changed();
    emit activeIndexChanged();
    emit navigationChanged();
    emit activeChanged(mActive);
}

int TabManager::addSession(const TabSession &session, int index) {
    const int pos = (index < 0 || index >= count()) ? mActive + 1 : index + 1;
    emit activeAboutToChange();
    mSessions.insert(pos, session);
    mActive = pos;
    rebuild();
    emit changed();
    emit activeIndexChanged();
    emit navigationChanged();
    emit activeChanged(mActive);
    return pos;
}

void TabManager::close(int index) {
    if (index < 0 || index >= count())
        return;
    if (count() == 1) {
        // The last tab cannot be closed; it is emptied instead.
        rememberClosed(mSessions.at(0), 0);
        emit activeAboutToChange();
        mSessions[0] = TabSession{};
        rebuild();
        emit changed();
        emit navigationChanged();
        emit activeChanged(0);
        return;
    }
    const bool closedActive = (index == mActive);
    rememberClosed(mSessions.at(index), index);
    if (closedActive)
        emit activeAboutToChange();
    mSessions.removeAt(index);
    if (index < mActive)
        --mActive;
    else if (closedActive)
        mActive = std::clamp(mActive, 0, count() - 1);
    rebuild();
    emit changed();
    emit activeIndexChanged();
    emit navigationChanged();
    if (closedActive)
        emit activeChanged(mActive);
}
