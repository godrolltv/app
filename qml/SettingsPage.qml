import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: settingsWindow
    objectName: "settingsPage"
    property bool shortcuts: false
    property bool showHeading: true
    signal editShortcut(bool inventory, Item trigger)

    readonly property color surfaceColor: "#1a1a1a"
    readonly property color rowColor: "#252525"
    readonly property color accentColor: "#09d7d0"
    readonly property color textColor: "#ffffff"
    readonly property color secondaryColor: "#aaaaaa"
    readonly property string mainFont: "Space Grotesk"
    function focusFirstControl() {
        if (shortcuts)
            globalShortcutButton.forceActiveFocus()
        else
            inAppSwitch.forceActiveFocus()
    }

    onShortcutsChanged: settingsScroll.contentItem.contentY = 0

    component SectionHeading: Label {
        Layout.fillWidth: true
        Layout.topMargin: 16
        Layout.bottomMargin: 4
        color: settingsWindow.textColor
        font.family: settingsWindow.mainFont
        font.pixelSize: 16
        font.weight: Font.DemiBold
        leftPadding: 12
    }

    component SettingSwitch: Switch {
        id: option
        property string description: ""
        Layout.fillWidth: true
        implicitHeight: Math.max(68, contentItem.implicitHeight + 24)
        leftPadding: 12
        rightPadding: 76
        topPadding: 12
        bottomPadding: 12
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        Accessible.description: description
        background: Rectangle {
            radius: 8
            color: option.hovered && option.enabled ? settingsWindow.rowColor : "transparent"
            border.width: option.visualFocus ? 2 : 0
            border.color: settingsWindow.accentColor
            Behavior on color { ColorAnimation { duration: 100 } }
        }
        contentItem: Column {
            spacing: 5
            Text {
                width: parent.width
                text: option.text
                color: option.enabled ? settingsWindow.textColor : settingsWindow.secondaryColor
                font.family: settingsWindow.mainFont
                font.pixelSize: 15
                font.weight: Font.Medium
                wrapMode: Text.WordWrap
            }
            Text {
                width: parent.width
                text: option.description
                color: settingsWindow.secondaryColor
                font.family: settingsWindow.mainFont
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
        }
        indicator: Rectangle {
            implicitWidth: 42
            implicitHeight: 24
            x: option.width - width - 12
            y: (option.height - height) / 2
            radius: height / 2
            color: !option.enabled ? "#444444" : (option.checked ? settingsWindow.accentColor : "#555555")
            Behavior on color { ColorAnimation { duration: 100 } }
            Rectangle {
                width: 18
                height: 18
                radius: 9
                y: 3
                x: option.checked ? parent.width - width - 3 : 3
                color: option.enabled ? "white" : "#aaaaaa"
                Behavior on x { NumberAnimation { duration: 100; easing.type: Easing.OutCubic } }
            }
        }
    }

    component ShortcutButton: Button {
        id: shortcutButton
        property string description: ""
        property bool unavailable: false
        Layout.fillWidth: true
        implicitHeight: contentItem.implicitHeight + 24
        padding: 12
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        Accessible.description: description
        background: Rectangle {
            radius: 8
            color: shortcutButton.down ? "#333333" : (shortcutButton.hovered ? settingsWindow.rowColor : "transparent")
            border.width: shortcutButton.visualFocus ? 2 : 0
            border.color: settingsWindow.accentColor
            Behavior on color { ColorAnimation { duration: 100 } }
        }
        contentItem: Column {
            spacing: 5
            Text {
                width: parent.width
                text: shortcutButton.text
                color: settingsWindow.textColor
                font.family: settingsWindow.mainFont
                font.pixelSize: 15
                font.weight: Font.Medium
                wrapMode: Text.WordWrap
            }
            Text {
                width: parent.width
                text: shortcutButton.description
                color: shortcutButton.unavailable ? "#ef8c70" : settingsWindow.secondaryColor
                font.family: settingsWindow.mainFont
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
        }
    }

    ColumnLayout {
        id: settingsContent
        anchors.fill: parent
        spacing: 12

        RowLayout {
            visible: settingsWindow.showHeading
            Layout.fillWidth: true
            spacing: 12
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                Text {
                    visible: settingsWindow.showHeading
                    text: settingsWindow.shortcuts ? "Shortcuts" : "Settings"
                    color: settingsWindow.textColor
                    font.family: settingsWindow.mainFont
                    font.pixelSize: 24
                    font.weight: Font.Bold
                }
            }
        }

        ScrollView {
            id: settingsScroll
            objectName: "settingsScroll"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ScrollBar.vertical.policy: ScrollBar.AsNeeded
            ColumnLayout {
                width: settingsScroll.availableWidth
                spacing: 2
                SectionHeading { text: "Browser"; Layout.topMargin: 4; visible: !settingsWindow.shortcuts }
                SettingSwitch {
                    id: inAppSwitch
                    visible: !settingsWindow.shortcuts
                    objectName: "inAppBrowserSwitch"
                    text: "In-app browser"
                    description: "Open weapons and My Inventory inside Godroll.tv Launcher."
                    checked: searchModel.inAppBrowser
                    onToggled: searchModel.inAppBrowser = checked
                }
                SettingSwitch {
                    objectName: "customWindowSwitch"
                    visible: !settingsWindow.shortcuts && searchModel.inAppBrowser && searchModel.customBrowserWindowAvailable
                    text: "Use Custom Window"
                    description: "Use Godroll.tv window controls. Restart the launcher to apply changes."
                    checked: searchModel.customBrowserWindow
                    enabled: searchModel.inAppBrowser
                    onToggled: searchModel.customBrowserWindow = checked
                }
                SettingSwitch {
                    objectName: "preferAppModeSwitch"
                    visible: !settingsWindow.shortcuts && !searchModel.inAppBrowser
                    text: "Prefer App Mode"
                    description: searchModel.inAppBrowser
                        ? "Turn off In-app browser to use this preference."
                        : "Use a separate Chrome window when Chrome is your default browser."
                    checked: searchModel.openInPWA
                    enabled: !searchModel.inAppBrowser
                    onToggled: searchModel.openInPWA = checked
                }

                ShortcutButton {
                    id: globalShortcutButton
                    visible: settingsWindow.shortcuts
                    objectName: "globalShortcutButton"
                    text: "Change Global Shortcut"
                    unavailable: !hotkey.registered
                    description: hotkey.shortcutText + (unavailable ? " · Unavailable" : " · Toggle the launcher")
                    onClicked: settingsWindow.editShortcut(false, globalShortcutButton)
                }
                ShortcutButton {
                    id: inventoryShortcutButton
                    visible: settingsWindow.shortcuts
                    objectName: "inventoryShortcutButton"
                    text: "Change My Inventory shortcut"
                    unavailable: appWindowHotkey.shortcutText.length > 0 && !appWindowHotkey.registered
                    description: appWindowHotkey.shortcutText.length === 0
                        ? "Not assigned · Open My Inventory"
                        : appWindowHotkey.shortcutText + (unavailable ? " · Unavailable" : " · Open My Inventory")
                    onClicked: settingsWindow.editShortcut(true, inventoryShortcutButton)
                }

                SectionHeading { text: "General"; visible: !settingsWindow.shortcuts }
                SettingSwitch {
                    objectName: "startupSwitch"
                    visible: !settingsWindow.shortcuts
                    text: "Start at Login"
                    description: "Start the launcher in the system tray when you sign in."
                    checked: trayIcon.startupEnabled
                    onToggled: trayIcon.startupEnabled = checked
                }
                SettingSwitch {
                    objectName: "autoRefreshSwitch"
                    visible: !settingsWindow.shortcuts
                    text: "Auto Refresh Weapon List"
                    description: "Keep weapon data up to date in the background."
                    checked: manifestChecker.autoRefresh
                    onToggled: manifestChecker.autoRefresh = checked
                }
            }
        }

    }
}
