import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: settingsWindow
    objectName: "settingsPage"
    property int currentTab: 0
    readonly property bool shortcuts: currentTab === 2
    readonly property bool shortcutMenuOpen: shortcutMode.popup.visible
    readonly property bool browser: currentTab === 1
    property bool showHeading: true
    signal editShortcut(int shortcutType, Item trigger)

    readonly property color surfaceColor: "#1a1a1a"
    readonly property color rowColor: "#252525"
    readonly property color accentColor: "#09d7d0"
    readonly property color textColor: "#ffffff"
    readonly property color secondaryColor: "#aaaaaa"
    readonly property string mainFont: "Space Grotesk"
    function focusFirstControl() {
        if (shortcuts)
            globalShortcutButton.forceActiveFocus()
        else if (browser)
            inAppSwitch.forceActiveFocus()
        else
            startupSwitch.forceActiveFocus()
    }

    onCurrentTabChanged: settingsScroll.contentItem.contentY = 0

    function revealFocus(control, row) {
        if (!control.visualFocus || !control.visible) return
        const view = settingsScroll.contentItem
        const target = row && row.height <= view.height ? row : control
        const top = target.mapToItem(view.contentItem, 0, 0).y
        const bottom = top + target.height
        if (top >= view.contentY && bottom <= view.contentY + view.height) return
        view.cancelFlick()
        const gap = Math.min(6, Math.max(0, (view.height - target.height) / 2))
        const y = top < view.contentY ? top - gap : bottom + gap - view.height
        view.contentY = Math.max(0, Math.min(y, view.contentHeight - view.height))
    }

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
        onVisualFocusChanged: settingsWindow.revealFocus(this)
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


    component HoverSection: Frame {
        id: section
        Layout.fillWidth: true
        padding: 12
        hoverEnabled: true
        background: Rectangle {
            radius: 8
            color: section.hovered && section.enabled ? settingsWindow.rowColor : "transparent"
            Behavior on color { ColorAnimation { duration: 100 } }
        }
    }

    component AppearanceSlider: ColumnLayout {
        id: appearanceOption
        property string label
        property string description
        property string suffix
        property alias from: control.from
        property alias to: control.to
        property alias value: control.value
        property alias stepSize: control.stepSize
        property int decimals: 0
        signal edited(real value)
        Layout.fillWidth: true
        Layout.leftMargin: 12
        Layout.rightMargin: 12
        Layout.topMargin: 12
        Layout.bottomMargin: 12
        spacing: 5
        Label {
            Layout.fillWidth: true
            text: appearanceOption.label
            color: control.visualFocus ? settingsWindow.accentColor : settingsWindow.textColor
            font.family: settingsWindow.mainFont
            font.pixelSize: 15
            font.weight: Font.Medium
            wrapMode: Text.WordWrap
        }
        Label {
            Layout.fillWidth: true
            text: appearanceOption.description
            visible: text.length > 0
            color: settingsWindow.secondaryColor
            font.family: settingsWindow.mainFont
            font.pixelSize: 13
            wrapMode: Text.WordWrap
        }
        Slider {
            id: control
            objectName: "appearanceSliderControl"
            onVisualFocusChanged: settingsWindow.revealFocus(this, appearanceOption)
            Layout.fillWidth: true
            implicitHeight: 48
            topPadding: 0
            leftPadding: 0
            rightPadding: 0
            bottomPadding: 24
            stepSize: 1
            snapMode: Slider.SnapAlways
            focusPolicy: Qt.StrongFocus
            hoverEnabled: true
            Accessible.name: appearanceOption.label
            Accessible.description: appearanceOption.description
            onMoved: appearanceOption.edited(Number(value.toFixed(appearanceOption.decimals)))
            background: Rectangle {
                x: control.leftPadding
                y: control.topPadding + (control.availableHeight - height) / 2
                width: control.availableWidth
                height: 4
                radius: 2
                color: control.hovered ? "#777777" : "#555555"
                Behavior on color { ColorAnimation { duration: 100 } }
                Rectangle {
                    width: control.visualPosition * parent.width
                    height: parent.height
                    radius: parent.radius
                    color: control.hovered ? "#45e5df" : settingsWindow.accentColor
                    Behavior on color { ColorAnimation { duration: 100 } }
                }
            }
            handle: Rectangle {
                x: control.leftPadding + control.visualPosition * (control.availableWidth - width)
                y: control.topPadding + (control.availableHeight - height) / 2
                width: 20
                height: 20
                radius: 10
                color: control.pressed ? settingsWindow.accentColor : (handleHover.hovered ? "#a6f5f1" : settingsWindow.textColor)
                HoverHandler { id: handleHover }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -4
                    radius: width / 2
                    visible: control.visualFocus
                    color: "transparent"
                    border.width: 2
                    border.color: settingsWindow.accentColor
                }
                Behavior on color { ColorAnimation { duration: 100 } }
            }
            Label {
                objectName: "sliderValueLabel"
                anchors.horizontalCenter: control.handle.horizontalCenter
                anchors.top: control.handle.bottom
                anchors.topMargin: 6
                text: Number(control.value.toFixed(appearanceOption.decimals)) + appearanceOption.suffix
                color: settingsWindow.secondaryColor
                font.family: settingsWindow.mainFont
                font.pixelSize: 13
                horizontalAlignment: Text.AlignHCenter
            }
        }
    }

    component ShortcutButton: Button {
        id: shortcutButton
        onVisualFocusChanged: settingsWindow.revealFocus(this)
        property string description: ""
        property string shortcutText: ""
        property bool unavailable: false
        Layout.fillWidth: true
        implicitHeight: Math.max(68, contentItem.implicitHeight + 24)
        padding: 12
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        Accessible.description: description + ". " + (shortcutText.length ? shortcutText : "None") + (unavailable ? ". Unavailable" : "")
        background: Rectangle {
            radius: 8
            color: shortcutButton.down ? "#333333" : (shortcutButton.hovered ? settingsWindow.rowColor : "transparent")
            border.width: shortcutButton.visualFocus ? 2 : 0
            border.color: settingsWindow.accentColor
            Behavior on color { ColorAnimation { duration: 100 } }
        }
        contentItem: RowLayout {
            spacing: 22
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 5
                Text {
                    Layout.fillWidth: true
                    text: shortcutButton.text
                    color: settingsWindow.textColor
                    font.family: settingsWindow.mainFont
                    font.pixelSize: 15
                    font.weight: Font.Medium
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    text: shortcutButton.description
                    color: settingsWindow.secondaryColor
                    font.family: settingsWindow.mainFont
                    font.pixelSize: 13
                    wrapMode: Text.WordWrap
                }
            }
            ColumnLayout {
                Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                Layout.maximumWidth: shortcutButton.availableWidth * 0.46
                spacing: 4
                Label {
                    Layout.fillWidth: true
                    text: shortcutButton.shortcutText.length ? shortcutButton.shortcutText : "None"
                    horizontalAlignment: Text.AlignRight
                    wrapMode: Text.WrapAnywhere
                    color: shortcutButton.unavailable ? "#ef8c70"
                        : shortcutButton.hovered ? settingsWindow.accentColor
                        : shortcutButton.shortcutText.length ? settingsWindow.textColor : settingsWindow.secondaryColor
                    font.family: settingsWindow.mainFont
                    font.pixelSize: 13
                    font.weight: Font.Medium
                    Behavior on color { ColorAnimation { duration: 100 } }
                }
                Label {
                    Layout.fillWidth: true
                    visible: shortcutButton.unavailable
                    text: "Unavailable"
                    horizontalAlignment: Text.AlignRight
                    color: "#ef8c70"
                    font.family: settingsWindow.mainFont
                    font.pixelSize: 12
                }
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
                SettingSwitch {
                    id: inAppSwitch
                    visible: settingsWindow.browser
                    objectName: "inAppBrowserSwitch"
                    text: "Godroll.tv Browser"
                    description: "Open weapons and My Inventory inside Godroll.tv Launcher."
                    checked: searchModel.inAppBrowser
                    onToggled: searchModel.inAppBrowser = checked
                }
                SettingSwitch {
                    objectName: "customWindowSwitch"
                    visible: settingsWindow.browser && searchModel.inAppBrowser && searchModel.customBrowserWindowAvailable
                    text: "Use Custom Window"
                    description: "Use Godroll.tv window controls."
                    checked: searchModel.customBrowserWindow
                    enabled: searchModel.inAppBrowser
                    onToggled: searchModel.customBrowserWindow = checked
                }
                SettingSwitch {
                    objectName: "hideBrowserHeaderSwitch"
                    visible: settingsWindow.browser && searchModel.inAppBrowser
                    text: "Hide Window Header"
                    description: "Hide the title bar and window buttons in either window style. Use Alt+F4 to hide the window."
                    checked: searchModel.hideBrowserHeader
                    onToggled: searchModel.hideBrowserHeader = checked
                }
                SettingSwitch {
                    objectName: "tabbedBrowsingSwitch"
                    visible: settingsWindow.browser && searchModel.inAppBrowser
                    text: "Tabbed Browsing"
                    description: "Open weapons and My Inventory in tabs."
                    checked: searchModel.tabbedBrowsing
                    onToggled: searchModel.tabbedBrowsing = checked
                }
                ColumnLayout {
                    visible: settingsWindow.browser && searchModel.inAppBrowser && searchModel.customBrowserWindow
                    Layout.fillWidth: true
                    spacing: 8
                    HoverSection {
                        objectName: "marginsHoverSection"
                        contentItem: ColumnLayout {
                        spacing: 4
                        RowLayout {
                            spacing: 6
                            Label {
                                text: "Margins"
                                color: settingsWindow.textColor
                                font.family: settingsWindow.mainFont
                                font.pixelSize: 15
                                font.weight: Font.Medium
                            }
                            Button {
                                id: marginsLock
                                onVisualFocusChanged: settingsWindow.revealFocus(this)
                                objectName: "marginsLockButton"
                                Layout.preferredWidth: 32
                                Layout.preferredHeight: 32
                                checkable: true
                                checked: searchModel.browserMarginsLocked
                                onToggled: searchModel.browserMarginsLocked = checked
                                hoverEnabled: true
                                Accessible.name: "Link horizontal and vertical margins"
                                ToolTip.visible: hovered
                                ToolTip.delay: 500
                                ToolTip.text: checked ? "Unlock margins" : "Lock margins together"
                                icon.source: checked ? "qrc:/qt/qml/GodrollLauncher/resources/lock-icon.svg" : "qrc:/qt/qml/GodrollLauncher/resources/unlock-icon.svg"
                                icon.width: 18
                                icon.height: 18
                                icon.color: checked ? settingsWindow.accentColor : settingsWindow.secondaryColor
                                background: Rectangle {
                                    radius: 6
                                    color: marginsLock.down ? "#333333" : (marginsLock.hovered ? settingsWindow.rowColor : "transparent")
                                    border.width: marginsLock.visualFocus ? 1 : 0
                                    border.color: settingsWindow.accentColor
                                    Behavior on color { ColorAnimation { duration: 100 } }
                                }
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: "Leave space around the browser window. Lock to adjust both margins together."
                            color: settingsWindow.secondaryColor
                            font.family: settingsWindow.mainFont
                            font.pixelSize: 13
                            wrapMode: Text.WordWrap
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            spacing: 24
                            AppearanceSlider {
                                objectName: "browserMarginSlider"
                                Layout.preferredWidth: 1
                                Layout.leftMargin: 0; Layout.rightMargin: 0
                                Layout.topMargin: 0; Layout.bottomMargin: 0
                                label: "Horizontal"
                                suffix: " px"
                                from: 0
                                to: 400
                                value: searchModel.browserWindowHorizontalMargin
                                onEdited: function(value) { searchModel.browserWindowHorizontalMargin = value }
                            }
                            AppearanceSlider {
                                objectName: "browserVerticalMarginSlider"
                                Layout.preferredWidth: 1
                                Layout.leftMargin: 0; Layout.rightMargin: 0
                                Layout.topMargin: 0; Layout.bottomMargin: 0
                                label: "Vertical"
                                suffix: " px"
                                from: 0
                                to: 400
                                value: searchModel.browserWindowVerticalMargin
                                onEdited: function(value) { searchModel.browserWindowVerticalMargin = value }
                            }
                        }
                        }
                    }
                    HoverSection {
                        objectName: "opacityHoverSection"
                        contentItem: AppearanceSlider {
                        objectName: "browserOpacitySlider"
                        label: "Window opacity"
                        description: "Adjust how much of the desktop shows through the browser window."
                        suffix: "%"
                        stepSize: 0.1
                        decimals: 1
                        from: 30; to: 100
                        value: searchModel.browserWindowOpacity
                        onEdited: function(value) { searchModel.browserWindowOpacity = value }
                        }
                    }
                }
                SettingSwitch {
                    objectName: "preferAppModeSwitch"
                    visible: settingsWindow.browser && !searchModel.inAppBrowser
                    text: "Prefer App Mode"
                    description: searchModel.inAppBrowser
                        ? "Turn off Godroll.tv Browser to use this preference."
                        : "Use a separate Chrome window when Chrome is your default browser."
                    checked: searchModel.openInPWA
                    enabled: !searchModel.inAppBrowser
                    onToggled: searchModel.openInPWA = checked
                }

                HoverSection {
                    visible: settingsWindow.shortcuts && destinyMonitor.supported
                    contentItem: RowLayout {
                        spacing: 16
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4
                            Label {
                                id: modeTitle
                                text: "Enable Shortcuts"
                                color: settingsWindow.textColor
                                font.family: settingsWindow.mainFont
                                font.pixelSize: 15
                                font.weight: Font.Medium
                            }
                            Label {
                                id: modeDescription
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                color: settingsWindow.secondaryColor
                                font.family: settingsWindow.mainFont
                                font.pixelSize: 13
                                text: "Use shortcuts anytime, while Destiny 2 is running, or only when Destiny 2 or Godroll.tv is in focus."
                            }
                        }
                        ComboBox {
                            id: shortcutMode
                            onVisualFocusChanged: settingsWindow.revealFocus(this)
                            objectName: "shortcutMode"
                            Layout.preferredWidth: 160
                            Layout.preferredHeight: 36
                            model: ["Always", "While Running", "While Focused"]
                            currentIndex: destinyMonitor.mode
                            onActivated: index => destinyMonitor.mode = index
                            Accessible.name: modeTitle.text
                            Accessible.description: modeDescription.text
                            font.family: settingsWindow.mainFont
                            font.pixelSize: 14
                            hoverEnabled: true
                            padding: 10
                            rightPadding: 32
                            indicator: Canvas {
                                width: 12
                                height: 8
                                anchors.right: parent.right
                                anchors.rightMargin: 12
                                anchors.verticalCenter: parent.verticalCenter
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.clearRect(0, 0, width, height)
                                    ctx.strokeStyle = settingsWindow.secondaryColor
                                    ctx.lineWidth = 1.6
                                    ctx.lineCap = ctx.lineJoin = "round"
                                    ctx.beginPath()
                                    ctx.moveTo(1, 1.5)
                                    ctx.lineTo(6, 6.5)
                                    ctx.lineTo(11, 1.5)
                                    ctx.stroke()
                                }
                            }
                            contentItem: Label {
                                text: shortcutMode.displayText
                                font: shortcutMode.font
                                color: settingsWindow.textColor
                                verticalAlignment: Text.AlignVCenter
                            }
                            background: Rectangle {
                                radius: 8
                                color: shortcutMode.hovered ? "#353535" : settingsWindow.rowColor
                                border.color: shortcutMode.visualFocus || shortcutMode.down ? settingsWindow.accentColor : "#555555"
                                Behavior on color { ColorAnimation { duration: 100 } }
                            }
                            delegate: ItemDelegate {
                                id: modeOption
                                required property int index
                                required property string modelData
                                width: ListView.view.width
                                height: 36
                                text: modelData
                                highlighted: shortcutMode.highlightedIndex === index
                                contentItem: Label {
                                    text: modeOption.text
                                    font: shortcutMode.font
                                    color: modeOption.index === shortcutMode.currentIndex ? settingsWindow.accentColor : settingsWindow.textColor
                                    verticalAlignment: Text.AlignVCenter
                                }
                                background: Rectangle {
                                    radius: 5
                                    color: modeOption.highlighted ? "#393939" : "transparent"
                                }
                            }
                            popup: Popup {
                                y: shortcutMode.height + 4
                                width: shortcutMode.width
                                padding: 4
                                contentItem: ListView {
                                    implicitHeight: contentHeight
                                    model: shortcutMode.delegateModel
                                    currentIndex: shortcutMode.highlightedIndex
                                    highlightMoveDuration: 0
                                }
                                background: Rectangle {
                                    radius: 8
                                    color: settingsWindow.rowColor
                                    border.color: "#555555"
                                }
                            }
                        }
                    }
                }
                SettingSwitch {
                    visible: settingsWindow.shortcuts && destinyMonitor.supported && destinyMonitor.mode !== 0
                    text: "Allow Weapon Search Outside the Game"
                    description: "Keep Toggle Launcher available in any app."
                    checked: destinyMonitor.allowLauncherShortcut
                    onToggled: destinyMonitor.allowLauncherShortcut = checked
                }
                ShortcutButton {
                    id: hideBrowserShortcutButton
                    visible: settingsWindow.shortcuts
                    text: "Toggle Browser"
                    shortcutText: hideBrowserHotkey.shortcutText
                    unavailable: hideBrowserHotkey.shortcutText.length > 0 && !hideBrowserHotkey.registered
                    description: "Show or hide browser windows without closing tabs."
                    onClicked: settingsWindow.editShortcut(2, hideBrowserShortcutButton)
                }
                ShortcutButton {
                    id: globalShortcutButton
                    visible: settingsWindow.shortcuts
                    objectName: "globalShortcutButton"
                    text: "Toggle Launcher"
                    shortcutText: hotkey.shortcutText
                    unavailable: hotkey.shortcutText.length > 0 && !hotkey.registered
                    description: "Show or hide Godroll.tv Launcher."
                    onClicked: settingsWindow.editShortcut(false, globalShortcutButton)
                }
                ShortcutButton {
                    id: inventoryShortcutButton
                    visible: settingsWindow.shortcuts
                    objectName: "inventoryShortcutButton"
                    text: "My Inventory"
                    shortcutText: appWindowHotkey.shortcutText
                    unavailable: appWindowHotkey.shortcutText.length > 0 && !appWindowHotkey.registered
                    description: "Open My Inventory, or hide it when already active."
                    onClicked: settingsWindow.editShortcut(true, inventoryShortcutButton)
                }

                SettingSwitch {
                    id: startupSwitch
                    objectName: "startupSwitch"
                    visible: settingsWindow.currentTab === 0
                    text: "Start at Login"
                    description: "Start the launcher in the system tray when you sign in."
                    checked: trayIcon.startupEnabled
                    onToggled: trayIcon.startupEnabled = checked
                }
                SettingSwitch {
                    objectName: "automaticallyLoadGodrollSwitch"
                    visible: settingsWindow.currentTab === 0
                    text: "Automatically Load Community Godroll"
                    description: "Automatically load the weapon's Community Godroll. Alternatively, hold Shift when opening a weapon to load it manually. Requires signing in to Godroll.tv in the browser you use."
                    checked: searchModel.automaticallyLoadGodroll
                    onToggled: searchModel.automaticallyLoadGodroll = checked
                }
                SettingSwitch {
                    objectName: "autoRefreshSwitch"
                    visible: settingsWindow.currentTab === 0
                    text: "Auto Refresh Weapon List"
                    description: "Keep weapon data up to date in the background."
                    checked: manifestChecker.autoRefresh
                    onToggled: manifestChecker.autoRefresh = checked
                }
            }
        }

    }
}
