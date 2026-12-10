import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Rectangle {
    id: shortcutDialog
    width: 450
    height: contentColumn.height + 48
    radius: 14
    color: "#1a1a1a"
    visible: false
    opacity: 0
    scale: 0.97
    transformOrigin: Item.Center

    property string mainFont: "Space Grotesk"
    property bool unavailableMode: false
    property string selectedShortcut: ""
    property bool selectionValid: false
    property string validationMessage: ""
    property bool closing: false
    property var shortcutController: hotkey
    property bool appWindowMode: false
    property bool hideBrowserMode: false
    signal closed()

    function validateSelection() {
        if (selectedShortcut.length === 0) {
            selectionValid = false
            validationMessage = "Press a shortcut to continue."
            return
        }
        const result = shortcutController.validateShortcutForUi(selectedShortcut)
        selectionValid = result.valid
        validationMessage = result.message
    }

    function openDialog(isUnavailable, forAppWindow) {
        if (visible)
            return
        hideBrowserMode = forAppWindow === 2
        appWindowMode = !hideBrowserMode && !!forAppWindow
        shortcutController = hideBrowserMode ? hideBrowserHotkey : (appWindowMode ? appWindowHotkey : hotkey)
        closing = false
        unavailableMode = isUnavailable && shortcutController.shortcutText.length > 0
        hotkey.suspendForShortcutCapture()
        appWindowHotkey.suspendForShortcutCapture()
        hideBrowserHotkey.suspendForShortcutCapture()
        selectedShortcut = shortcutController.shortcutText
        validateSelection()
        visible = true
        openAnimation.restart()
        Qt.callLater(function() { shortcutField.forceActiveFocus() })
    }

    function focusInput() {
        shortcutField.forceActiveFocus()
    }

    function closeDialog() {
        if (!visible || closing)
            return
        closing = true
        closeAnimation.restart()
    }

    ParallelAnimation {
        id: openAnimation
        NumberAnimation { target: shortcutDialog; property: "opacity"; from: 0; to: 1; duration: 150; easing.type: Easing.OutCubic }
        NumberAnimation { target: shortcutDialog; property: "scale"; from: 0.97; to: 1; duration: 180; easing.type: Easing.OutBack }
    }

    ParallelAnimation {
        id: closeAnimation
        NumberAnimation { target: shortcutDialog; property: "opacity"; to: 0; duration: 110; easing.type: Easing.InCubic }
        NumberAnimation { target: shortcutDialog; property: "scale"; to: 0.98; duration: 110; easing.type: Easing.InCubic }
        onFinished: {
            shortcutDialog.visible = false
            shortcutDialog.closing = false
            hotkey.resumeAfterShortcutCapture()
            appWindowHotkey.resumeAfterShortcutCapture()
            hideBrowserHotkey.resumeAfterShortcutCapture()
            shortcutDialog.closed()
        }
    }

    ColumnLayout {
        id: contentColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 24
        spacing: 16

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Image {
                width: 48
                height: 48
                source: "qrc:/qt/qml/GodrollLauncher/resources/logo.svg"
                fillMode: Image.PreserveAspectFit
                sourceSize: Qt.size(48, 48)
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4

                Text {
                    Layout.fillWidth: true
                    text: shortcutDialog.hideBrowserMode
                        ? (shortcutDialog.unavailableMode ? "Toggle Browser Shortcut Unavailable" : "Change Toggle Browser Shortcut")
                        : shortcutDialog.appWindowMode
                        ? (shortcutDialog.unavailableMode ? "My Inventory Shortcut Unavailable" : "Change My Inventory shortcut")
                        : (shortcutDialog.unavailableMode ? "Global Shortcut Unavailable" : "Change Global Shortcut")
                    wrapMode: Text.WordWrap
                    font.family: shortcutDialog.mainFont
                    font.pixelSize: 20
                    font.weight: Font.Bold
                    color: "white"
                }

                Text {
                    Layout.fillWidth: true
                    text: shortcutDialog.unavailableMode
                        ? "Your saved shortcut is already being used. You can choose a new one below."
                        : shortcutDialog.hideBrowserMode
                            ? "Show or hide Godroll.tv Browser windows without closing tabs or toggling the launcher."
                        : (shortcutDialog.appWindowMode
                            ? "Bring My Inventory to the front, or close it when already active."
                            : "Choose the shortcut that toggles Godroll.tv Launcher.")
                    font.family: shortcutDialog.mainFont
                    font.pixelSize: 13
                    color: "#aaaaaa"
                    wrapMode: Text.WordWrap
                }
            }
        }

        TextField {
            id: shortcutField
            Layout.fillWidth: true
            Layout.preferredHeight: 48
            text: shortcutDialog.selectedShortcut
            readOnly: false
            selectByMouse: false
            cursorVisible: false
            horizontalAlignment: TextInput.AlignHCenter
            verticalAlignment: TextInput.AlignVCenter
            font.family: shortcutDialog.mainFont
            font.pixelSize: 16
            font.weight: Font.DemiBold
            color: "white"
            placeholderText: "Press a shortcut"
            placeholderTextColor: "#777777"

            background: Rectangle {
                color: "#252525"
                radius: 8
                border.width: 2
                border.color: shortcutField.activeFocus
                    ? (shortcutDialog.selectionValid ? "#09d7d0" : "#ef6464")
                    : "#3a3a3a"

                Behavior on border.color { ColorAnimation { duration: 140; easing.type: Easing.OutCubic } }
            }

            Keys.priority: Keys.BeforeItem
            Keys.onShortcutOverride: function(event) {
                // Keep modified Tab chords in the recorder instead of focus navigation.
                if (event.key === Qt.Key_Backtab ||
                    (event.key === Qt.Key_Tab && (event.modifiers &
                        (Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) !== 0))
                    event.accepted = true
            }
            Keys.onPressed: function(event) {
                if (event.key === Qt.Key_Escape) {
                    event.accepted = true
                    shortcutDialog.closeDialog()
                    return
                }
                if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                    const modifiedTab = event.key === Qt.Key_Backtab ||
                        (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) !== 0
                    if (!modifiedTab) {
                        event.accepted = false
                        return
                    }
                }
                event.accepted = true
                const modifiers = event.key === Qt.Key_Backtab ? event.modifiers | Qt.ShiftModifier : event.modifiers
                const captured = shortcutDialog.shortcutController.shortcutFromKey(event.key, modifiers)
                if (captured.length === 0)
                    return
                shortcutDialog.selectedShortcut = captured
                shortcutDialog.validateSelection()
            }
            Keys.onReleased: function(event) { event.accepted = true }
        }

        Text {
            Layout.fillWidth: true
            text: shortcutDialog.validationMessage
            font.family: shortcutDialog.mainFont
            font.pixelSize: 12
            color: shortcutDialog.selectionValid ? "#09d7d0" : "#ef6464"
            wrapMode: Text.WordWrap

            Behavior on color { ColorAnimation { duration: 140; easing.type: Easing.OutCubic } }
        }

        Text {
            Layout.fillWidth: true
            text: shortcutDialog.appWindowMode
                ? "Shift+Tab overrides backward navigation in other apps and may conflict with game overlays. You can choose another shortcut."
                : "Letters and numbers require Alt, Ctrl, Shift, or Windows. Available function keys can be used alone."
            font.family: shortcutDialog.mainFont
            font.pixelSize: 12
            color: "#888888"
            wrapMode: Text.WordWrap
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Button {
                id: clearShortcutButton
                text: "Clear"
                Layout.preferredWidth: 90
                Layout.preferredHeight: 40
                enabled: shortcutDialog.shortcutController.shortcutText.length > 0
                focusPolicy: Qt.StrongFocus
                hoverEnabled: true
                onClicked: {
                    shortcutDialog.shortcutController.clearShortcut()
                    shortcutDialog.closeDialog()
                }
                background: Rectangle {
                    radius: 8
                    color: "transparent"
                    border.width: clearShortcutButton.visualFocus ? 2 : 0
                    border.color: "#09d7d0"
                    Behavior on border.color { ColorAnimation { duration: 120 } }
                }
                contentItem: Text {
                    text: clearShortcutButton.text
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    font.family: shortcutDialog.mainFont
                    font.pixelSize: 14
                    font.underline: true
                    color: !clearShortcutButton.enabled ? "#888888"
                        : clearShortcutButton.hovered || clearShortcutButton.visualFocus ? "#09d7d0" : "white"
                    Behavior on color { ColorAnimation { duration: 120 } }
                }
            }

            Item { Layout.fillWidth: true }

            Rectangle {
                id: cancelButton
                Layout.preferredWidth: shortcutDialog.unavailableMode ? 100 : 90
                Layout.preferredHeight: 40
                activeFocusOnTab: true
                color: cancelMouse.containsMouse ? "#333333" : "#252525"
                border.color: activeFocus ? "#09d7d0" : "#555555"
                border.width: activeFocus ? 2 : 1
                radius: 8
                scale: cancelMouse.pressed ? 0.98 : 1

                Behavior on color { ColorAnimation { duration: 120; easing.type: Easing.OutCubic } }
                Behavior on border.color { ColorAnimation { duration: 120; easing.type: Easing.OutCubic } }
                Behavior on border.width { NumberAnimation { duration: 100; easing.type: Easing.OutCubic } }
                Behavior on scale { NumberAnimation { duration: 80; easing.type: Easing.OutCubic } }

                Keys.onEscapePressed: shortcutDialog.closeDialog()
                Keys.onReturnPressed: shortcutDialog.closeDialog()
                Keys.onEnterPressed: shortcutDialog.closeDialog()
                Keys.onSpacePressed: shortcutDialog.closeDialog()

                Text {
                    anchors.centerIn: parent
                    text: shortcutDialog.unavailableMode ? "Not Now" : "Cancel"
                    font.family: shortcutDialog.mainFont
                    font.pixelSize: 14
                    color: "white"
                }

                MouseArea {
                    id: cancelMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: shortcutDialog.closeDialog()
                }
            }

            Rectangle {
                id: saveButton
                Layout.preferredWidth: 120
                Layout.preferredHeight: 40
                activeFocusOnTab: shortcutDialog.selectionValid
                color: !shortcutDialog.selectionValid
                    ? "#555555"
                    : (saveMouse.containsMouse ? "#0bc5bf" : "#09d7d0")
                border.width: activeFocus ? 2 : 0
                border.color: activeFocus ? "white" : "transparent"
                radius: 8
                scale: saveMouse.pressed && shortcutDialog.selectionValid ? 0.98 : 1

                Behavior on color { ColorAnimation { duration: 120; easing.type: Easing.OutCubic } }
                Behavior on border.color { ColorAnimation { duration: 120; easing.type: Easing.OutCubic } }
                Behavior on border.width { NumberAnimation { duration: 100; easing.type: Easing.OutCubic } }
                Behavior on scale { NumberAnimation { duration: 80; easing.type: Easing.OutCubic } }

                function saveShortcut() {
                    if (!shortcutDialog.selectionValid)
                        return
                    if (shortcutDialog.shortcutController.setShortcut(shortcutDialog.selectedShortcut)) {
                        shortcutDialog.closeDialog()
                    } else {
                        shortcutDialog.validateSelection()
                    }
                }

                Keys.onEscapePressed: shortcutDialog.closeDialog()
                Keys.onReturnPressed: saveButton.saveShortcut()
                Keys.onEnterPressed: saveButton.saveShortcut()
                Keys.onSpacePressed: saveButton.saveShortcut()

                Text {
                    anchors.centerIn: parent
                    text: "Save"
                    font.family: shortcutDialog.mainFont
                    font.pixelSize: 14
                    font.weight: Font.Bold
                    color: shortcutDialog.selectionValid ? "#1a1a1a" : "#888888"

                    Behavior on color { ColorAnimation { duration: 120; easing.type: Easing.OutCubic } }
                }

                MouseArea {
                    id: saveMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    enabled: shortcutDialog.selectionValid
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: saveButton.saveShortcut()
                }
            }
        }
    }

    Rectangle {
        id: closeButton
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 8
        width: 28
        height: 28
        radius: 14
        color: closeMouse.containsMouse ? "#333333" : "transparent"
        scale: closeMouse.pressed ? 0.92 : 1

        Behavior on color { ColorAnimation { duration: 120; easing.type: Easing.OutCubic } }
        Behavior on scale { NumberAnimation { duration: 80; easing.type: Easing.OutCubic } }

        Image {
            anchors.centerIn: parent
            width: 16
            height: 16
            source: "qrc:/qt/qml/GodrollLauncher/resources/close-icon.svg"
            opacity: closeMouse.containsMouse ? 1 : 0.6

            Behavior on opacity { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
        }

        MouseArea {
            id: closeMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: shortcutDialog.closeDialog()
        }
    }
}
