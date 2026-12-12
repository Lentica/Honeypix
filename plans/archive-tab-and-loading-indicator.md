# Archive tabs (bugfix) + folder scan indicator (feature)

Two separate changes in Honeypix (fork of qimgv-plus), deliberately not bundled:

| | Change | Nature | Commit |
|---|---|---|---|
| A | Opening an archive in a new tab behaves like a document, and its arrows walk the parent folder | **Bugfix** — the behaviour contradicts `openArchivesInFolderView`; no new capability | `fix(tabs): open an archive in a new tab as its folder view` |
| B | Nothing tells the user a large folder is still being scanned | **Feature** — the app never had any loading feedback; new API surface across manager/model/presenter/controller/QML | `feat(folderview): show a loading indicator while a folder scan runs` |

Approved decisions: the archive tab keeps a `Back` entry to the folder it came from; the indicator is shown **only while the grid is empty** (never over an already-populated grid).

## A. Bugfix — archive opened in a new tab opens as a document

### Symptoms as reported
- New tab launches straight into the images instead of the archive's folder view.
- Prev/next (arrows) changes *archives* instead of images inside the current one.
- Closing the image viewer lands on the zip's root listing, not the folder view you came from.

### Root cause chain
1. `DirectoryPresenter::onItemOpenedInNewTab()` — `src/components/directorypresenter.cpp:681-691`
   Any item that is not a directory falls into the `else` branch, so an archive emits
   `fileActivatedInNewTab(parentFolder, archivePath)`.
2. `Core::openFileInNewTab()` — `src/core.cpp:1072-1079`
   Passes both paths straight to `ui.tabs.addTabAt(dir, file)`.
3. `TabManager::addTabAt()` — `src/components/navigation/tabmanager.cpp:88-104`
   Any non-empty `filePath` forces `session.viewMode = MODE_DOCUMENT`. There is no way to ask
   for a folder-view tab.
4. `Core::onActiveTabChanged()` — `src/core.cpp:1005-1035`
   `folderMode` requires `session.viewMode == MODE_FOLDERVIEW`, which it is not, so the tab is
   put into the document view and `PendingDocumentLoad::SpecificPath` loads the archive **as a
   document** (`loadPath()` on a `.zip` decodes its first entry) while the model underneath is
   still the **parent folder**. Prev/next therefore walk the parent folder = other archives.
   Closing the viewer runs `Core::enableFolderView()` on that parent-folder model, so you land on
   the directory listing, not the archive's contents.

### Proposed change (minimal)
- `TabManager::addTabAt(const QString &path, const QString &filePath = {}, std::optional<ViewMode> viewMode = std::nullopt)`
  — explicit mode wins; current behaviour stays the default.
- `Core::openFileInNewTab()`:
  ```cpp
  if (opensArchiveInFolderView(filePath)) {
      const int pos = ui.tabs.addTabAt(clean(filePath), {}, MODE_FOLDERVIEW);
      ui.tabs.sessionAt(pos).history.record(clean(dirPath)); // Back returns to the folder
      return;
  }
  ```
  `Core::setDirectory()` (`src/core.cpp:2529-2534`) already routes archive paths to
  `model->setArchive()`, so the tab loads correctly with no other change.
- Add `TabManager::sessionAt(int)` (bounds-checked).

Behaviour afterwards: new tab shows the archive's entry grid; arrows inside the viewer walk
entries of that archive; closing the viewer returns to that grid; Back returns to the folder
the archive was opened from.

## B. Feature — no loading feedback when a directory scan is slow

### Root cause
The scan is already asynchronous — `DirectoryManager::setDirectory()` sets `isScanning = true`
and starts a `DirectoryScanner` on `QThreadPool` (`directorymanager.cpp:461-469`, archive
equivalent `setArchive()` `:471-500`); completion clears the flag and emits `loaded(path)`
(`:1446-1447`). Nothing exposes the *start*, and the UI has no busy element at all:

- `DirectoryModel` has no `isLoading()` / `scanStarted()`.
- `FolderGridController` has no loading property (`src/gui/quick/ui/folderview/foldergridcontroller.h:51-71`).
- `FolderGridView.qml` has no spinner, overlay or empty-state (`src/gui/quick/ui/FolderGridView.qml`).
- The manager clears `fileEntryVec`/`dirEntryVec` up front, so a slow folder shows a genuinely
  empty grid with no explanation.

### Design

This is new surface, not a repair: the scanners already run off-thread, but no state is published. Adding it means touching five layers, so it ships separately from A.

1. `DirectoryManager`: `emit scanStarted(path)` immediately after `isScanning = true` in
   `setDirectory()`, `setDirectoryRecursive()` and `setArchive()`; add
   `[[nodiscard]] bool isScanning() const`.
2. `DirectoryModel`: re-emit `scanStarted()`, add `bool isLoading() const`.
3. Forward through the existing UI-events path (`src/gui/ports/uievents.h`) as
   `folderScanStateChanged(bool)`, wired in `quickfolderviewactions.cpp` into
   `FolderGridController::setLoading(bool)`.
4. `FolderGridController`: `Q_PROPERTY(bool loading ...)`, `loadingChanged()`.
5. `FolderGridView.qml`: overlay bound to `controller.loading && thumbnails.count === 0`, with a
   `Timer { interval: 200 }` debounce so small folders do not flash. Content: indeterminate
   `ProgressBar` (the themed one at `src/gui/quick/style/ProgressBar.qml`) + `qsTr("Loading…")`,
   centred, `z` above the grid, translucent `Theme.tokens.surfaceView` backdrop.
6. Optional but cheap: while scanning, the tab title already shows the folder name; leave it.

Cancellation is out of scope (the manager already supports a cancel token if it is ever wanted).

## 3. Tests

- `tests/unit/tst_tabmanager.cpp`: `addTabAt` honours an explicit `MODE_FOLDERVIEW`; archive path
  lands as a folder tab; history records the parent folder.
- `tests/unit/tst_folderview.cpp`: `loading` is true between `scanStarted()` and `loaded()`,
  false after, and false for a cached/fast directory.
- Optional QML test in `tests/qml/`: overlay visible only while `loading && count === 0`.

## 4. Verification

- Build with the existing preset, run the unit suite.
- Manual: open a 50 GB folder (spinner appears within ~200 ms, disappears on completion);
  open a `.cbz` in a new tab (grid, not first image); arrows inside viewer move within the
  archive; close viewer → archive grid; Back → parent folder.
- Both `openArchivesInFolderView` settings must behave sanely: setting off keeps today's
  document-view behaviour for the new tab (explicitly out of scope to change).

## Risks

- `addTabAt` signature change touches `tests/unit/tst_tabmanager.cpp` and `Core` callers only.
- Spinner false-positives if `loaded()` is emitted for an empty path in error paths — guard on
  `path` matching the current model path.
