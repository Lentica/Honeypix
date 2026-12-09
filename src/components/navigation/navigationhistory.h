#pragma once

#include <QString>
#include <QStringList>

#include <optional>

// The back/forward history of one navigation location: the directories a
// Back/Forward pair steps through. Core drives it (historyBack() /
// historyForward()); the policy lives here so it can be tested on its own.
//
// - record() is a move to a new location: the directory left is remembered on
//   the back list (which keeps at most kMaxEntries entries) and the forward
//   list is dropped.
// - goBack() / goForward() step, remembering the directory left on the other
//   list.
// - consumeBack() takes the last remembered directory without recording
//   anything forward: the file-list view returns to the folder it was opened
//   from, and the transient list is not a directory to come back to.
//
// Paths are stored as given; the caller normalizes them. GUI thread only.
class NavigationHistory {
public:
    // The back list holds at most this many directories.
    static constexpr int kMaxEntries = 100;

    [[nodiscard]] bool canGoBack() const;
    [[nodiscard]] bool canGoForward() const;

    // A move away from fromPath: remembers it and drops the forward list. An
    // empty fromPath (no directory yet) is ignored.
    void record(const QString &fromPath);

    // The directory to go back to, or none when the back list is empty.
    // Remembers fromPath on the forward list.
    [[nodiscard]] std::optional<QString> goBack(const QString &fromPath);

    // The directory to go forward to, or none when the forward list is empty.
    // Remembers fromPath on the back list.
    [[nodiscard]] std::optional<QString> goForward(const QString &fromPath);

    // Takes the last remembered directory without recording it forward.
    [[nodiscard]] std::optional<QString> consumeBack();

    // For tests and diagnostics.
    [[nodiscard]] const QStringList &backList() const;
    [[nodiscard]] const QStringList &forwardList() const;

private:
    QStringList mBack;
    QStringList mForward;
};
