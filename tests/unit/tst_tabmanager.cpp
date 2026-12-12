#include <QSignalSpy>
#include <QTest>

#include "components/navigation/tabmanager.h"
#include "testsuites.h"

// The tabs of one window: adding, activating and closing, and what a new tab
// copies from the active one.
class TabManagerTests : public QObject {
  Q_OBJECT

private slots:
  void startsWithOneEmptyTab() {
    TabManager tabs;
    QCOMPARE(tabs.count(), 1);
    QCOMPARE(tabs.activeIndex(), 0);
    QVERIFY(tabs.active().directoryPath.isEmpty());
    QVERIFY(!tabs.active().history.canGoBack());
    QCOMPARE(tabs.tabs().size(), 1);
    QCOMPARE(tabs.tabs().at(0).toMap().value(QStringLiteral("title")).toString(), QString());
    QCOMPARE(tabs.tabs().at(0).toMap().value(QStringLiteral("active")).toBool(), true);
  }

  void aNewTabCopiesTheFolderAndViewModeOnly() {
    TabManager tabs;
    tabs.active().directoryPath = QStringLiteral("C:/pics");
    tabs.active().viewMode = MODE_FOLDERVIEW;
    tabs.active().currentFilePath = QStringLiteral("C:/pics/1.png");
    tabs.active().history.record(QStringLiteral("C:/other"));

    QSignalSpy aboutToChange(&tabs, &TabManager::activeAboutToChange);
    QSignalSpy activeChanged(&tabs, &TabManager::activeChanged);
    const int index = tabs.addTabAfter();

    QCOMPARE(index, 1);
    QCOMPARE(tabs.count(), 2);
    QCOMPARE(tabs.activeIndex(), 1);
    QCOMPARE(tabs.active().directoryPath, QStringLiteral("C:/pics"));
    QCOMPARE(int(tabs.active().viewMode), int(MODE_FOLDERVIEW));
    QVERIFY(tabs.active().currentFilePath.isEmpty());
    QVERIFY(!tabs.active().history.canGoBack());
    QCOMPARE(aboutToChange.count(), 1);
    QCOMPARE(activeChanged.count(), 1);
    QCOMPARE(activeChanged.first().at(0).toInt(), 1);
  }

  void activatingATabMovesTheIndex() {
    TabManager tabs;
    tabs.addTabAfter();
    QCOMPARE(tabs.activeIndex(), 1);

    QSignalSpy aboutToChange(&tabs, &TabManager::activeAboutToChange);
    QSignalSpy activeChanged(&tabs, &TabManager::activeChanged);
    tabs.activate(0);
    QCOMPARE(tabs.activeIndex(), 0);
    QCOMPARE(aboutToChange.count(), 1);
    QCOMPARE(activeChanged.count(), 1);
    QCOMPARE(activeChanged.first().at(0).toInt(), 0);

    // Activating the tab that is already active changes nothing.
    aboutToChange.clear();
    activeChanged.clear();
    tabs.activate(0);
    QCOMPARE(aboutToChange.count(), 0);
    QCOMPARE(activeChanged.count(), 0);
  }

  void closingTheActiveTabActivatesANeighbour() {
    TabManager tabs;
    tabs.addTabAfter();
    tabs.addTabAfter();
    QCOMPARE(tabs.activeIndex(), 2);

    QSignalSpy activeChanged(&tabs, &TabManager::activeChanged);
    tabs.close(2);
    QCOMPARE(tabs.count(), 2);
    QCOMPARE(tabs.activeIndex(), 1);
    QCOMPARE(activeChanged.count(), 1);
    QCOMPARE(activeChanged.first().at(0).toInt(), 1);
  }

  void closingAnotherTabKeepsTheActiveSession() {
    TabManager tabs;
    tabs.addTabAfter();
    tabs.addTabAfter();
    QCOMPARE(tabs.activeIndex(), 2);

    QSignalSpy activeChanged(&tabs, &TabManager::activeChanged);
    tabs.close(0);
    QCOMPARE(tabs.count(), 2);
    QCOMPARE(tabs.activeIndex(), 1);
    QCOMPARE(activeChanged.count(), 0);
  }

  void theLastTabIsEmptiedNotClosed() {
    TabManager tabs;
    tabs.active().directoryPath = QStringLiteral("C:/pics");

    QSignalSpy activeChanged(&tabs, &TabManager::activeChanged);
    tabs.close(0);
    QCOMPARE(tabs.count(), 1);
    QVERIFY(tabs.active().directoryPath.isEmpty());
    QCOMPARE(activeChanged.count(), 1);
  }

  void tabTitlesAreTheFolderNames() {
    TabManager tabs;
    tabs.active().directoryPath = QStringLiteral("C:/pics/holiday");
    tabs.addTabAfter();
    QCOMPARE(tabs.tabs().at(0).toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("holiday"));
    QCOMPARE(tabs.tabs().at(1).toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("holiday"));
  }

  void aBackgroundTabDoesNotBecomeActive() {
    TabManager tabs;
    tabs.active().directoryPath = QStringLiteral("C:/pics");

    QSignalSpy aboutToChange(&tabs, &TabManager::activeAboutToChange);
    QSignalSpy activeChanged(&tabs, &TabManager::activeChanged);
    const int index = tabs.addTabAt(QStringLiteral("C:/pics/holiday"));

    QCOMPARE(index, 1);
    QCOMPARE(tabs.count(), 2);
    QCOMPARE(tabs.activeIndex(), 0);
    QCOMPARE(tabs.active().directoryPath, QStringLiteral("C:/pics"));
    QCOMPARE(tabs.tabs().at(1).toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("holiday"));
    QCOMPARE(tabs.tabs().at(1).toMap().value(QStringLiteral("active")).toBool(), false);
    QCOMPARE(aboutToChange.count(), 0);
    QCOMPARE(activeChanged.count(), 0);
  }

  // Navigating in the active tab updates its title without a tab switch.
  void sessionChangedRefreshesTheTitle() {
    TabManager tabs;
    tabs.active().directoryPath = QStringLiteral("C:/pics");
    QSignalSpy changed(&tabs, &TabManager::changed);

    tabs.active().directoryPath = QStringLiteral("C:/pics/holiday/more");
    tabs.sessionChanged();

    QCOMPARE(changed.count(), 1);
    QCOMPARE(tabs.tabs().at(0).toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("more"));
  }

  // The strip's Back/Forward buttons follow the active tab's history.
  void navigationAvailabilityFollowsTheActiveHistory() {
    TabManager tabs;
    QSignalSpy availability(&tabs, &TabManager::navigationChanged);
    QVERIFY(!tabs.canGoBack());
    QVERIFY(!tabs.canGoForward());

    tabs.active().history.record(QStringLiteral("C:/pics"));
    tabs.sessionChanged();
    QVERIFY(availability.count() >= 1);
    QVERIFY(tabs.canGoBack());
    QVERIFY(!tabs.canGoForward());

    // Another tab has its own, empty, history.
    tabs.addTabAfter();
    QVERIFY(!tabs.canGoBack());
    QVERIFY(!tabs.canGoForward());
  }

  void anImageOpensInItsOwnTabShowingThatImage() {
    TabManager tabs;
    tabs.active().directoryPath = QStringLiteral("C:/a");
    tabs.active().viewMode = MODE_FOLDERVIEW;

    const int index = tabs.addTabAt(QStringLiteral("C:/b"),
                                   QStringLiteral("C:/b/pic.png"));
    QCOMPARE(index, 1);
    QCOMPARE(tabs.activeIndex(), 0);  // background tab
    QCOMPARE(tabs.tabs().at(1).toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("b"));

    tabs.activate(1);
    QCOMPARE(tabs.active().directoryPath, QStringLiteral("C:/b"));
    QCOMPARE(tabs.active().currentFilePath, QStringLiteral("C:/b/pic.png"));
    QCOMPARE(int(tabs.active().viewMode), int(MODE_DOCUMENT));
  }

  void anArchiveTabOpensAsItsFolderViewAndKeepsABackEntry() {
    TabManager tabs;
    tabs.active().directoryPath = QStringLiteral("C:/comics");

    const int index = tabs.addTabAt(QStringLiteral("C:/comics/vol1.cbz"),
                                    QString(), MODE_FOLDERVIEW);
    QCOMPARE(index, 1);
    QCOMPARE(tabs.activeIndex(), 0);  // background tab: loads when picked
    TabSession *session = tabs.sessionAt(index);
    QVERIFY(session != nullptr);
    QCOMPARE(session->directoryPath, QStringLiteral("C:/comics/vol1.cbz"));
    QVERIFY(session->currentFilePath.isEmpty());
    // The tab starts inside the archive and remembers the folder it came from.
    session->history.record(QStringLiteral("C:/comics"));

    tabs.activate(1);
    QCOMPARE(int(tabs.active().viewMode), int(MODE_FOLDERVIEW));
    QVERIFY(tabs.canGoBack());
    QVERIFY(!tabs.canGoForward());
  }

  void sessionAtIsNullOutsideTheTabRange() {
    TabManager tabs;
    QVERIFY(tabs.sessionAt(-1) == nullptr);
    QVERIFY(tabs.sessionAt(tabs.count()) == nullptr);
    QVERIFY(tabs.sessionAt(0) != nullptr);
  }

  void aClosedTabReopensAtItsOldPosition() {
    TabManager tabs;
    tabs.active().directoryPath = QStringLiteral("C:/a");
    tabs.active().history.record(QStringLiteral("C:/before"));
    const int second = tabs.addTabAt(QStringLiteral("C:/b"));
    QCOMPARE(second, 1);
    // Give the second tab a history of its own, to see it come back too.
    tabs.activate(1);
    tabs.active().history.record(QStringLiteral("C:/b-origin"));
    tabs.activate(0);

    QSignalSpy activeChanged(&tabs, &TabManager::activeChanged);
    tabs.close(1);
    QCOMPARE(tabs.count(), 1);
    QCOMPARE(tabs.activeIndex(), 0);

    tabs.reopenClosed();
    QCOMPARE(tabs.count(), 2);
    QCOMPARE(tabs.activeIndex(), 1);
    QCOMPARE(tabs.active().directoryPath, QStringLiteral("C:/b"));
    QVERIFY(tabs.canGoBack());
    QCOMPARE(activeChanged.count(), 1);
    QCOMPARE(activeChanged.first().at(0).toInt(), 1);

    // Nothing left to reopen: no tab is added.
    tabs.reopenClosed();
    QCOMPARE(tabs.count(), 2);
  }

  void reopeningRestoresTheHistoryOfTheClosedTab() {
    TabManager tabs;
    tabs.active().directoryPath = QStringLiteral("C:/a");
    tabs.addTabAfter();  // second tab copies C:/a
    tabs.close(1);
    QCOMPARE(tabs.count(), 1);
    tabs.reopenClosed();
    QCOMPARE(tabs.count(), 2);
    QVERIFY(tabs.tabs().at(1).toMap().value(QStringLiteral("path")).toString()
            == QStringLiteral("C:/a"));
    QCOMPARE(tabs.tabs().at(1).toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("a"));
  }

  // Only the newest closed tabs are remembered.
  void theClosedTabListIsCapped() {
    TabManager tabs;
    tabs.active().directoryPath = QStringLiteral("C:/base");
    for (int i = 0; i < 30; ++i) {
      tabs.addTabAt(QStringLiteral("C:/t%1").arg(i));
      tabs.close(1);  // the background tab added above
    }
    // 10 remembered: reopening 10 times works, the 11th adds nothing.
    for (int i = 0; i < 10; ++i)
      tabs.reopenClosed();
    const int after = tabs.count();
    tabs.reopenClosed();
    QCOMPARE(tabs.count(), after);
  }
};

int runTabManagerTests(int argc, char **argv) {
  TabManagerTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "tst_tabmanager.moc"
