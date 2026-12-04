import QtQuick
import QtQuick.Window
import "../qml"

Window {
    width: 700
    height: 660
    color: "transparent"
    property Item trigger: null

    SearchWindow {
        id: weapons
        objectName: "weaponsPage"
        anchors.centerIn: parent
        enabled: !settings.visible && !editor.visible
    }
    Rectangle {
        anchors.fill: parent
        visible: settings.visible || editor.visible
        color: "#99000000"
        MouseArea { anchors.fill: parent }
    }
    SettingsDialog {
        id: settings
        objectName: "settingsDialog"
        anchors.centerIn: parent
        enabled: !editor.visible
        onEditShortcutRequested: function(inventory, source) {
            trigger = source
            editor.openDialog(false, inventory)
        }
        Component.onCompleted: openDialog()
    }
    Rectangle {
        anchors.fill: settings
        radius: settings.radius
        visible: editor.visible
        color: "#99000000"
        MouseArea { anchors.fill: parent }
    }
    ShortcutDialog {
        id: editor
        objectName: "settingsShortcutDialog"
        anchors.centerIn: parent
        onClosed: if (trigger) trigger.forceActiveFocus()
    }
}
