pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import wynpix.bridges
import wynpix.style

// The window's tab strip, like the one of Windows Explorer: one tab per
// navigation location, each with its own history. The Back and Forward
// buttons run the folder actions, which act on the active tab's history. The
// Quick UI host owns the tabs (MainWindowShell over TabManager); this file
// lays the strip out and forwards the clicks.
//
// The strip is hidden in fullscreen (Main.qml decides).
Item {
    id: root
    property MainWindowShell shell
    // Keeps the strip from fading out while it is hovered in fullscreen; the
    // strip is shown on demand there (FullscreenChromeController).
    property FullscreenChromeController chrome

    readonly property int barHeight: 32
    readonly property int tabWidth: 190
    readonly property int tabSpacing: 2
    readonly property int edgeMargin: 4
    // The path of the tab under the mouse, for the tooltip below the strip
    // (a tooltip inside a tab would be clipped by the strip's Flickable).
    property string hoveredPath

    implicitHeight: barHeight

    ToolTip {
        visible: root.hoveredPath.length > 0
        text: root.hoveredPath
        y: root.height + StyleConstants.toolTipOffset
    }

    HoverHandler {
        enabled: root.shell.fullscreen
        onHoveredChanged: if (root.chrome) root.chrome.setTabStripHovered(hovered)
    }

    // Keeps the active tab in view (Edge does the same): with more tabs than
    // fit, activating one from the keyboard would otherwise leave it off
    // screen.
    function ensureActiveVisible() {
        let index = -1;
        for (let i = 0; i < root.shell.tabs.length; ++i) {
            if (root.shell.tabs[i].active) {
                index = i;
                break;
            }
        }
        const tab = index >= 0 ? tabsRow.children[index] : null;
        if (!tab)
            return;
        if (tab.x < strip.contentX)
            strip.contentX = tab.x;
        else if (tab.x + tab.width > strip.contentX + strip.width)
            strip.contentX = tab.x + tab.width - strip.width;
    }

    Connections {
        target: root.shell

        // Only a tab change scrolls it into view: navigating inside the active
        // tab must not undo a manual scroll of the strip.
        function onActiveTabChanged() { root.ensureActiveVisible(); }
    }

    Component.onCompleted: root.ensureActiveVisible()

    Rectangle {
        anchors.fill: parent
        color: Theme.tokens.surfaceChrome
    }

    OverlayHeaderButton {
        id: backButton

        glyph: FluentIcons.ArrowPrevious20
        glyphColor: Theme.tokens.iconOnChrome
        size: root.barHeight
        enabled: root.shell.canGoBack
        opacity: enabled ? 1 : 0.35
        anchors.left: parent.left
        anchors.leftMargin: root.edgeMargin
        anchors.verticalCenter: parent.verticalCenter
        onClicked: Actions.invoke("folderBack")
    }

    OverlayHeaderButton {
        id: forwardButton

        glyph: FluentIcons.ArrowNext20
        glyphColor: Theme.tokens.iconOnChrome
        size: root.barHeight
        enabled: root.shell.canGoForward
        opacity: enabled ? 1 : 0.35
        anchors.left: backButton.right
        anchors.verticalCenter: parent.verticalCenter
        onClicked: Actions.invoke("folderForward")
    }

    OverlayHeaderButton {
        id: newTabButton

        glyph: FluentIcons.Add16
        glyphColor: Theme.tokens.iconOnChrome
        size: root.barHeight
        anchors.right: parent.right
        anchors.rightMargin: root.edgeMargin
        anchors.verticalCenter: parent.verticalCenter
        onClicked: root.shell.newTab()
    }

    // The tabs scroll sideways when they do not fit.
    Flickable {
        id: strip

        anchors.left: forwardButton.right
        anchors.right: newTabButton.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.leftMargin: root.edgeMargin
        anchors.rightMargin: root.edgeMargin
        contentWidth: tabsRow.implicitWidth
        contentHeight: height
        flickableDirection: Flickable.HorizontalFlick
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentWidth > width
        // A narrower window may hide the active tab.
        onWidthChanged: root.ensureActiveVisible()

        // The wheel scrolls the tabs sideways when they do not fit.
        WheelHandler {
            onWheel: event => {
                const maxX = Math.max(0, strip.contentWidth - strip.width);
                strip.contentX = Math.max(0, Math.min(maxX, strip.contentX - event.angleDelta.y));
            }
        }

        Row {
            id: tabsRow

            height: strip.height
            spacing: root.tabSpacing

            Repeater {
                model: root.shell.tabs

                delegate: Item {
                    id: tabItem

                    required property var modelData
                    required property int index

                    readonly property bool selected: modelData.active

                    width: Math.min(root.tabWidth, Math.max(90, strip.width / Math.max(1, root.shell.tabs.length)))
                    height: tabsRow.height

                    Rectangle {
                        anchors.fill: parent
                        anchors.margins: 2
                        radius: StyleConstants.controlRadius
                        color: tabItem.selected ? Theme.tokens.surfaceViewRaised
                             : tabMouse.containsMouse ? Theme.tokens.fillHover
                             : "transparent"
                    }

                    Label {
                        anchors.left: parent.left
                        anchors.right: closeButton.left
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: 10
                        anchors.rightMargin: 4
                        text: tabItem.modelData.title.length > 0 ? tabItem.modelData.title : qsTr("New tab")
                        color: Theme.tokens.textOnChrome
                        elide: Text.ElideMiddle
                    }

                    MouseArea {
                        id: tabMouse

                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
                        onClicked: mouse => {
                            // Like Explorer and Edge: the left button selects,
                            // the middle button closes (the last tab has no
                            // close button and is not closed this way either).
                            if (mouse.button === Qt.MiddleButton) {
                                if (root.shell.tabs.length > 1)
                                    root.shell.closeTab(tabItem.index);
                            } else {
                                root.shell.activateTab(tabItem.index);
                            }
                        }
                        onContainsMouseChanged: {
                            if (containsMouse)
                                root.hoveredPath = tabItem.modelData.path;
                            else if (root.hoveredPath === tabItem.modelData.path)
                                root.hoveredPath = "";
                        }
                    }

                    OverlayHeaderButton {
                        id: closeButton

                        glyph: FluentIcons.Dismiss16
                        glyphColor: Theme.tokens.iconOnChrome
                        size: root.barHeight - 8
                        anchors.right: parent.right
                        anchors.rightMargin: 4
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root.shell.tabs.length > 1
                                 && (tabMouse.containsMouse || tabItem.selected)
                        onClicked: root.shell.closeTab(tabItem.index)
                    }
                }
            }
        }
    }
}
