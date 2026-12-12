#pragma once

#include <QList>
#include <QObject>
#include <QVariantList>

#include <optional>

#include "components/navigation/tabsession.h"

// The tabs of one window: a list of TabSession with one active. Core works on
// the active session (UiPorts::tabs); the tab strip reads tabs() and calls
// the invokables. Switching tabs only moves the active index and emits
// activeChanged(); Core then loads the new active session.
//
// Always holds at least one tab. GUI thread only.
class TabManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed FINAL)
    Q_PROPERTY(int activeIndex READ activeIndex NOTIFY activeIndexChanged FINAL)
    // One map per tab: {"title": QString (the folder or archive name, empty
    // for a new tab), "path": QString (its full path, for the tooltip),
    // "active": bool}.
    Q_PROPERTY(QVariantList tabs READ tabs NOTIFY changed FINAL)
    // Whether the active tab's history has an entry to step to.
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY navigationChanged FINAL)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY navigationChanged FINAL)

public:
    explicit TabManager(QObject *parent = nullptr);

    [[nodiscard]] int count() const;
    [[nodiscard]] int activeIndex() const;
    [[nodiscard]] const QVariantList &tabs() const;
    [[nodiscard]] bool canGoBack() const;
    [[nodiscard]] bool canGoForward() const;

    [[nodiscard]] TabSession &active();
    [[nodiscard]] const TabSession &active() const;

    // The session at index, or nullptr when index is out of range.
    [[nodiscard]] TabSession *sessionAt(int index);

    // Adds a tab after index (-1: after the active one) and makes it active.
    // The new tab starts at the active session's folder and view mode, without
    // its image or history (a new tab shows the current folder). Returns its
    // index.
    int addTabAfter(int index = -1);
    // Adds a copy of session after index (-1: after the active one) and makes
    // it active. Returns its index.
    int addSession(const TabSession &session, int index = -1);
    // Adds a background tab after the active one showing path, without
    // activating it: it loads when the user switches to it. Returns its index.
    // With a filePath the tab shows that image of the folder in the document
    // view; without one it copies the active tab's view mode. An explicit
    // viewMode wins over both, for a tab that shows a folder or an archive
    // as a grid.
    int addTabAt(const QString &path, const QString &filePath = QString(),
                 std::optional<ViewMode> viewMode = std::nullopt);
    // Reopens the last closed tab at its old position, and activates it.
    // Nothing happens when no tab was closed yet.
    void reopenClosed();
    // The active tab navigated or its history changed: the strip re-reads the
    // titles and the navigation availability.
    void sessionChanged();

    // Makes index active (clamped to [0, count)). Loading the session is
    // Core's job: it happens when activeChanged() arrives.
    Q_INVOKABLE void activate(int index);
    // Removes index. The last tab cannot be closed; it is cleared instead.
    // A remaining neighbour becomes active when the closed tab was active.
    Q_INVOKABLE void close(int index);

signals:
    // The tab count, order or titles changed (the strip re-reads tabs()).
    void changed();
    void activeIndexChanged();
    // The active session is about to change: Core snapshots the current one.
    void activeAboutToChange();
    // The active session changed: Core loads it.
    void activeChanged(int index);
    // canGoBack()/canGoForward() may have changed.
    void navigationChanged();

private:
    void rebuild();
    void setActiveIndex(int index, bool loadTheSession);
    // Remembers a closed tab for reopenClosed(); keeps the newest entries.
    void rememberClosed(const TabSession &session, int index);

    struct ClosedTab {
        TabSession session;
        int index = 0;
    };
    static constexpr int kMaxClosedTabs = 10;

    QList<TabSession> mSessions;
    QList<ClosedTab> mClosedTabs;
    QVariantList mTabs;
    int mActive = 0;
};
