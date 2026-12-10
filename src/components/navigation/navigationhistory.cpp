#include "navigationhistory.h"

bool NavigationHistory::canGoBack() const {
    return !mBack.isEmpty();
}

bool NavigationHistory::canGoForward() const {
    return !mForward.isEmpty();
}

void NavigationHistory::record(const QString &fromPath) {
    if (fromPath.isEmpty())
        return;
    mBack.append(fromPath);
    if (mBack.count() > kMaxEntries)
        mBack.removeFirst();
    mForward.clear();
}

std::optional<QString> NavigationHistory::goBack(const QString &fromPath) {
    if (mBack.isEmpty())
        return std::nullopt;
    const QString target = mBack.takeLast();
    if (!fromPath.isEmpty()) {
        mForward.append(fromPath);
        if (mForward.count() > kMaxEntries)
            mForward.removeFirst();
    }
    return target;
}

std::optional<QString> NavigationHistory::goForward(const QString &fromPath) {
    if (mForward.isEmpty())
        return std::nullopt;
    const QString target = mForward.takeLast();
    if (!fromPath.isEmpty()) {
        mBack.append(fromPath);
        if (mBack.count() > kMaxEntries)
            mBack.removeFirst();
    }
    return target;
}

std::optional<QString> NavigationHistory::consumeBack() {
    if (mBack.isEmpty())
        return std::nullopt;
    return mBack.takeLast();
}

const QStringList &NavigationHistory::backList() const {
    return mBack;
}

const QStringList &NavigationHistory::forwardList() const {
    return mForward;
}
