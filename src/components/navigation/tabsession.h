#pragma once

#include <QString>

#include "components/navigation/navigationhistory.h"
#include "settings_types.h"

// The navigation state of one tab: the folder or archive it shows, the image
// it last showed, its view mode and its back/forward history.
//
// The Quick UI host owns the tabs (TabManager, UiPorts::tabs). Core works on
// the active session and keeps it current as it navigates, so switching tabs
// only has to load the new active session.
class TabSession {
public:
    // The folder or archive the tab shows; empty for a tab that has not been
    // navigated yet.
    QString directoryPath;
    // The image the tab last showed, and what the grid selects and scrolls
    // to when the tab is restored; empty for a tab in the folder view without
    // a selection.
    QString currentFilePath;
    ViewMode viewMode = MODE_DOCUMENT;
    NavigationHistory history;
};
