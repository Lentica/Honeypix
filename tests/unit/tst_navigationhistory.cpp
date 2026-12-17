#include <QTest>

#include "components/navigation/navigationhistory.h"
#include "testsuites.h"

// The back/forward policy Core drives for Back / Forward (historyBack() /
// historyForward()): a normal move records the directory left and drops the
// forward list; Back and Forward step between the two lists.
class NavigationHistoryTests : public QObject {
  Q_OBJECT

private slots:
  void emptyHistoryGoesNowhere() {
    NavigationHistory history;
    QVERIFY(!history.canGoBack());
    QVERIFY(!history.canGoForward());
    QVERIFY(!history.goBack(QStringLiteral("C:/b")).has_value());
    QVERIFY(!history.goForward(QStringLiteral("C:/b")).has_value());
    QVERIFY(!history.consumeBack().has_value());
  }

  void recordRemembersTheDirectoryLeft() {
    NavigationHistory history;
    history.record(QStringLiteral("C:/a"));
    history.record(QStringLiteral("C:/b"));
    QVERIFY(history.canGoBack());
    QCOMPARE(history.backList(), QStringList({QStringLiteral("C:/a"), QStringLiteral("C:/b")}));
  }

  void recordIgnoresAnEmptyDirectory() {
    NavigationHistory history;
    history.record(QString());
    QVERIFY(!history.canGoBack());
  }

  void goBackStepsAndRemembersForward() {
    NavigationHistory history;
    history.record(QStringLiteral("C:/a"));
    history.record(QStringLiteral("C:/b"));
    const std::optional<QString> target = history.goBack(QStringLiteral("C:/c"));
    QVERIFY(target.has_value());
    QCOMPARE(*target, QStringLiteral("C:/b"));
    QCOMPARE(history.backList(), QStringList({QStringLiteral("C:/a")}));
    QCOMPARE(history.forwardList(), QStringList({QStringLiteral("C:/c")}));
  }

  void goForwardStepsAndRemembersBack() {
    NavigationHistory history;
    history.record(QStringLiteral("C:/a"));
    history.record(QStringLiteral("C:/b"));
    QVERIFY(history.goBack(QStringLiteral("C:/c")).has_value());
    const std::optional<QString> target = history.goForward(QStringLiteral("C:/b"));
    QVERIFY(target.has_value());
    QCOMPARE(*target, QStringLiteral("C:/c"));
    QCOMPARE(history.backList(), QStringList({QStringLiteral("C:/a"), QStringLiteral("C:/b")}));
    QVERIFY(!history.canGoForward());
  }

  void aNewMoveDropsTheForwardList() {
    NavigationHistory history;
    history.record(QStringLiteral("C:/a"));
    history.record(QStringLiteral("C:/b"));
    QVERIFY(history.goBack(QStringLiteral("C:/c")).has_value());
    QVERIFY(history.canGoForward());
    history.record(QStringLiteral("C:/b"));
    QVERIFY(!history.canGoForward());
    QCOMPARE(history.backList(), QStringList({QStringLiteral("C:/a"), QStringLiteral("C:/b")}));
  }

  void theBackListIsCapped() {
    NavigationHistory history;
    for (int i = 0; i < NavigationHistory::kMaxEntries + 5; ++i)
      history.record(QStringLiteral("C:/dir%1").arg(i));
    QCOMPARE(history.backList().size(), NavigationHistory::kMaxEntries);
    // The oldest entries fell off; the newest is kept.
    QCOMPARE(history.backList().last(),
             QStringLiteral("C:/dir%1").arg(NavigationHistory::kMaxEntries + 4));
    QCOMPARE(history.backList().first(), QStringLiteral("C:/dir5"));
  }

  void theForwardListIsCappedToo() {
    NavigationHistory history;
    // record() caps the back list, and only goBack() grows the forward list
    // (record() clears it), so fill the back list first and then step through
    // every entry.
    for (int i = 0; i < NavigationHistory::kMaxEntries + 5; ++i)
      history.record(QStringLiteral("C:/dir%1").arg(i));
    QCOMPARE(history.backList().size(), NavigationHistory::kMaxEntries);
    QString current = QStringLiteral("C:/current");
    while (history.canGoBack()) {
      const std::optional<QString> target = history.goBack(current);
      QVERIFY(target.has_value());
      current = *target;
      QVERIFY(history.forwardList().size() <= NavigationHistory::kMaxEntries);
    }
    QCOMPARE(history.forwardList().size(), NavigationHistory::kMaxEntries);
  }

  void consumeBackDoesNotRecordForward() {
    NavigationHistory history;
    history.record(QStringLiteral("C:/a"));
    history.record(QStringLiteral("C:/b"));
    const std::optional<QString> target = history.consumeBack();
    QVERIFY(target.has_value());
    QCOMPARE(*target, QStringLiteral("C:/b"));
    QVERIFY(!history.canGoForward());
    QCOMPARE(history.backList(), QStringList({QStringLiteral("C:/a")}));
  }
};

int runNavigationHistoryTests(int argc, char **argv) {
  NavigationHistoryTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "tst_navigationhistory.moc"
