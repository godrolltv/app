import QtQuick
import QtQuick.Window
import QtQuick.Controls.Basic
import QtQuick.Layouts

Rectangle {
    id: dialog
    objectName: "settingsDialog"
    width: parent ? parent.width * 0.8 : 560
    height: Math.min(620, Screen.desktopAvailableHeight - 96)
    radius: 14
    color: "#1a1a1a"
    visible: false
    opacity: 0
    scale: 0.97
    property alias currentTab: tabs.currentIndex
    property bool closing: false
    readonly property bool settingsFocusActive: visible && Window.active
    signal closed()
    signal editShortcutRequested(int shortcutType, Item trigger)

    onSettingsFocusActiveChanged: {
        appWindowHotkey.setSettingsFocusSuspended(settingsFocusActive)
        hideBrowserHotkey.setSettingsFocusSuspended(settingsFocusActive)
    }
    Component.onDestruction: {
        appWindowHotkey.setSettingsFocusSuspended(false)
        hideBrowserHotkey.setSettingsFocusSuspended(false)
    }

    function openDialog() {
        closing = false
        closeAnimation.stop()
        visible = true
        openAnimation.restart()
        focusCurrentPage()
    }
    function focusCurrentPage() { settingsPage.focusFirstControl() }
    function closeDialog() {
        if (!visible || closing) return
        closing = true
        openAnimation.stop()
        closeAnimation.restart()
    }

    ParallelAnimation {
        id: openAnimation
        NumberAnimation { target: dialog; property: "opacity"; to: 1; duration: 150; easing.type: Easing.OutCubic }
        NumberAnimation { target: dialog; property: "scale"; to: 1; duration: 150; easing.type: Easing.OutCubic }
    }
    ParallelAnimation {
        id: closeAnimation
        NumberAnimation { target: dialog; property: "opacity"; to: 0; duration: 110; easing.type: Easing.InCubic }
        NumberAnimation { target: dialog; property: "scale"; to: 0.98; duration: 110; easing.type: Easing.InCubic }
        onFinished: {
            dialog.visible = false
            dialog.closing = false
            dialog.closed()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 16
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Image {
                source: "qrc:/qt/qml/GodrollLauncher/resources/logo.svg"
                Layout.preferredWidth: 40
                Layout.preferredHeight: 40
                sourceSize: Qt.size(40, 40)
                fillMode: Image.PreserveAspectFit
            }
            Text {
                text: "Settings"
                color: "white"
                font.family: "Space Grotesk"
                font.pixelSize: 24
                font.weight: Font.Bold
                Layout.fillWidth: true
            }
            Button {
                id: closeButton
                objectName: "closeSettingsButton"
                Layout.preferredWidth: 44
                Layout.preferredHeight: 44
                Accessible.name: "Close Settings"
                hoverEnabled: true
                onClicked: dialog.closeDialog()
                contentItem: Image {
                    source: "qrc:/qt/qml/GodrollLauncher/resources/close-icon.svg"
                    sourceSize: Qt.size(22, 22)
                    fillMode: Image.PreserveAspectFit
                }
                padding: 11
                background: Rectangle {
                    radius: 8
                    color: closeButton.hovered ? "#303030" : "transparent"
                    border.width: closeButton.visualFocus ? 2 : 0
                    border.color: "#09d7d0"
                    Behavior on color { ColorAnimation { duration: 100 } }
                }
            }
        }
        TabBar {
            id: tabs
            objectName: "settingsTabs"
            Layout.fillWidth: true
            Layout.preferredHeight: 44
            spacing: 4
            padding: 4
            background: Rectangle { color: "#252525"; radius: 8 }
            component SettingsTab: TabButton {
                id: tab
                // Fill the padded content area instead of retaining TabButton's
                // implicit-height alignment inside the bar.
                implicitHeight: 36
                height: tabs.availableHeight
                y: 0
                font.family: "Space Grotesk"
                font.pixelSize: 14
                font.weight: checked ? Font.DemiBold : Font.Medium
                hoverEnabled: true
                contentItem: Text {
                    text: tab.text
                    font: tab.font
                    color: tab.checked ? "#1a1a1a" : (tab.hovered ? "white" : "#bbbbbb")
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    Behavior on color { ColorAnimation { duration: 100 } }
                }
                background: Rectangle {
                    radius: 5
                    color: tab.checked ? "#09d7d0" : (tab.hovered ? "#353535" : "transparent")
                    border.width: tab.visualFocus ? 2 : 0
                    border.color: "white"
                    Behavior on color { ColorAnimation { duration: 100 } }
                }
            }
            SettingsTab { objectName: "settingsTab"; text: "General" }
            SettingsTab { objectName: "browserTab"; text: "Browser" }
            SettingsTab { objectName: "shortcutsTab"; text: "Shortcuts" }
        }
        SettingsPage {
            id: settingsPage
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentTab: tabs.currentIndex
            showHeading: false
            onEditShortcut: function(shortcutType, trigger) {
                dialog.editShortcutRequested(shortcutType, trigger)
            }
        }
    }
    Shortcut {
        sequence: "Escape"
        enabled: dialog.visible && dialog.enabled && !settingsPage.shortcutMenuOpen
        onActivated: dialog.closeDialog()
    }
}
