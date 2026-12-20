import QtQuick
import QtQuick.Window
import QtQuick.Layouts

Window {
    id: root
    objectName: "launcherWindow"
    signal launcherPreviewRequested()
    signal launcherPreviewFinished()
    width: 700
    height: Math.max(searchWindowComponent.height + 20,
        settingsDialog.visible ? settingsDialog.height + 40 : 0)
    visible: false  // Show after the window has completed initialization
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool
    color: "transparent"
    opacity: 0  // Start invisible, animate in

    // Track loading state
    property bool isLoading: true
    property bool bootComplete: false
    
    // Loading message text (changes for manifest reload)
    property string loadingMessage: "Loading weapons..."
    
    // Track if we're in the process of hiding (for animation)
    property bool isHiding: false
    // Prevent initial/deferred activation events from being mistaken for focus loss.
    property bool isShowing: false
    // Track if ESC was pressed (to do reset after hide animation)
    property bool escPressed: false
    property int visibilityRevision: 0
    function traceVisibility(event) {
        if (typeof focusTrace === "undefined") return
        focusTrace.record(event, {visible: root.visible, active: root.active,
            opacity: root.opacity, isHiding: root.isHiding, isShowing: root.isShowing,
            revision: root.visibilityRevision, bootComplete: root.bootComplete,
            modal: root.blockingModalVisible, queryLength: searchModel.searchQuery.length,
            animationRunning: hideAnimation.running,
            focusItem: root.activeFocusItem ? root.activeFocusItem.objectName : ""})
    }
    
    property string promptedVersion: ""
    property bool browserPreparingVisible: false
    property bool blockingModalVisible: browserPreparingVisible || updateDialog.visible || updateErrorDialog.visible || shortcutDialog.visible || settingsDialog.visible
    property Item shortcutTrigger: null
    
    // Track if this is a manual update check (should always show dialog)
    property bool manualUpdateCheck: false
    property bool pendingManualResult: false
    readonly property bool canShowUpdate: bootComplete && visible && active && !isHiding

    // Opacity animation for smooth show/hide
    Behavior on opacity {
        NumberAnimation {
            duration: 200
            easing.type: Easing.OutCubic
        }
    }
    
    NumberAnimation {
        id: hideAnimation
        target: root
        property: "opacity"
        to: 0
        duration: 200
        easing.type: Easing.OutCubic
        onRunningChanged: root.traceVisibility("launcher.hide-animation-running")
        onFinished: {
            root.traceVisibility("launcher.hide-animation-finished")
            if (root.isHiding) {
                if (escPressed) {
                    // ESC was pressed, do reset
                    root.traceVisibility("launcher.before-clear-search")
                    searchModel.clearSearch()
                    root.traceVisibility("launcher.before-reset-scroll")
                    searchWindowComponent.resetScrollPosition()
                    escPressed = false
                }
                root.hide()
                root.traceVisibility("launcher.after-native-hide")
                isHiding = false
                root.isShowing = false
            }
        }
    }

    // Center on screen
    Component.onCompleted: {
        x = (Screen.width - width) / 2
        y = (Screen.height - height) / 3
    }

    function completeBoot() {
        if (root.bootComplete)
            return
        root.bootComplete = true

        if (!startHidden) {
            Qt.callLater(function() { root.forceShowWindow() })
        }

        if (!hotkey.registered && hotkey.shortcutText.length > 0) {
            Qt.callLater(function() {
                root.forceShowWindow()
                shortcutDialog.openDialog(true)
            })
        }

        // Background checks begin only after the main boot path completes.
        updateChecker.checkForUpdatesIfNeeded()
    }
    
    onVisibleChanged: root.traceVisibility("launcher.visible-changed")

    function showPendingUpdate() {
        if (!root.canShowUpdate || updateSuccessNotification.visible || updateChecker.downloading)
            return
        if (root.pendingManualResult) {
            root.pendingManualResult = false
            if (updateChecker.checkError.length) {
                updateErrorDialog.show(updateChecker.checkError)
            } else {
                updateErrorDialog.hide()
                updateDialog.show()
            }
            return
        }
        if (root.blockingModalVisible || root.manualUpdateCheck || !updateChecker.shouldNotifyUpdate ||
                root.promptedVersion === updateChecker.latestVersion)
            return
        updateDialog.show()
    }

    Connections {
        target: updateChecker
        function onCheckingChanged() {
            if (updateChecker.checking)
                root.pendingManualResult = false
        }
        function onUpdateCheckComplete(updateAvailable) {
            root.pendingManualResult = root.manualUpdateCheck
            root.manualUpdateCheck = false
            if (root.pendingManualResult || (updateAvailable && !searchModel.searchQuery.length))
                root.showPendingUpdate()
        }

        function onUpdateCheckFailed(error) {
            root.pendingManualResult = root.manualUpdateCheck
            root.manualUpdateCheck = false
            if (root.pendingManualResult)
                root.showPendingUpdate()
        }
        
        function onJustUpdated(version) {
            // Show a notification that we just updated
            console.log("Just updated to version:", version)
            if (root.canShowUpdate && !root.blockingModalVisible)
                updateSuccessNotification.showNotification(version)
        }
    }

    // Keep window vertically centered when height changes
    onHeightChanged: {
        y = (Screen.height - height) / 3
    }

    // Update loading state when weapons are loaded
    Connections {
        target: searchModel
        function onWeaponsLoaded() {
            root.isLoading = false
            if (!root.blockingModalVisible)
                searchWindowComponent.focusSearchInput()
        }
    }
    
    // Handle weapon reload (F5)
    Connections {
        target: weaponLoader
        function onReloadStarted() {
            // Refresh in place: keep the last successful list searchable.
            root.isLoading = !root.bootComplete
        }
        function onReloadFinished(updated) {
            root.isLoading = false
            root.loadingMessage = "Loading weapons..."
        }
        function onLoadFailed(message) {
            root.isLoading = false
        }
        function onWeaponsLoaded() {
            root.isLoading = false
            root.loadingMessage = "Loading weapons..."
            if (!root.blockingModalVisible)
                searchWindowComponent.focusSearchInput()
        }
    }

    // Handle manifest checker
    Connections {
        target: manifestChecker
        function onManifestChanged() {
            root.loadingMessage = "Updating weapon database..."
        }
    }

    // Hide when focus is lost (no reset, just hide with animation)
    onActiveChanged: {
        root.traceVisibility("launcher.active-changed")
        if (active && !isLoading) {
            // Check manifest when app comes to foreground
            manifestChecker.checkIfNeeded()
        }
        if (active) {
            isShowing = false
            if (root.bootComplete && !root.manualUpdateCheck && !root.pendingManualResult &&
                    !updateDialog.visible && !updateErrorDialog.visible)
                updateChecker.checkForUpdatesIfNeeded()
            Qt.callLater(root.showPendingUpdate)
        }
        if (!active && visible && !blockingModalVisible &&
                !ignoreFocusLoss && !isHiding && !isShowing) {
            hideWindow(false)
        }
    }

    Connections {
        target: hotkey
        function onActivated() {
            if (!destinyMonitor.allowLauncherShortcut && destinyMonitor.shortcutsPaused()) return
            if (root.bootComplete) {
                if (!root.visible || root.opacity <= 0.001 || root.isHiding)
                    root.launcherPreviewRequested()
                toggleWindow()
            }
        }
    }

    Connections {
        target: trayIcon
        function onSettingsRequested() {
            if (!root.bootComplete)
                return
            if (root.blockingModalVisible) {
                root.forceShowWindow()
                return
            }
            root.forceShowWindow()
            settingsDialog.openDialog()
        }
        function onShowHideRequested() {
            if (root.bootComplete)
                toggleWindow()
        }
        function onForceShowRequested() {
            if (root.bootComplete)
                forceShowWindow()
        }
        function onHotkeyEditingStarted() {
            if (!root.bootComplete)
                return
            root.ignoreFocusLoss = true
            root.forceShowWindow()
        }
        function onHotkeyEditingFinished() {
            if (!root.bootComplete)
                return
            root.ignoreFocusLoss = false
            root.forceShowWindow()
        }
        function onHotkeyEditorRequested() {
            if (!root.bootComplete)
                return
            root.forceShowWindow()
            Qt.callLater(function() { shortcutDialog.openDialog(false) })
        }
        function onAppWindowHotkeyEditorRequested() {
            if (!root.bootComplete)
                return
            root.forceShowWindow()
            Qt.callLater(function() { shortcutDialog.openDialog(!appWindowHotkey.registered, true) })
        }
        function onCheckForUpdatesRequested() {
            if (!updateChecker.downloading && !updateDialog.visible) {
                root.manualUpdateCheck = true
                updateChecker.checkForUpdates()
            }
            root.forceShowWindow()
        }
    }

    function toggleWindow() {
        if (root.blockingModalVisible) {
            forceShowWindow()
            return
        }
        // Treat stale visible-but-transparent/hiding states as hidden and recover them.
        if (!root.visible || root.opacity <= 0.001 || root.isHiding) {
            forceShowWindow()
        } else {
            hideWindow(false)
        }
    }

    function forceShowWindow() {
        root.traceVisibility("launcher.force-show")
        var revision = ++root.visibilityRevision
        hideAnimation.stop()
        root.isHiding = false
        root.isShowing = true
        root.show()
        root.opacity = 1
        root.raise()

        // Activation can be ignored if requested in the same event that creates/shows
        // a native tool window, so repeat it on the next event-loop turn.
        Qt.callLater(function() {
            root.traceVisibility("launcher.deferred-show")
            if (revision !== root.visibilityRevision || root.isHiding)
                return
            root.show()
            root.opacity = 1
            root.raise()
            root.requestActivate()
            if (shortcutDialog.visible)
                shortcutDialog.focusInput()
            else if (updateErrorDialog.visible)
                updateErrorDialog.focusPrimaryAction()
            else if (settingsDialog.visible)
                settingsDialog.focusCurrentPage()
            else
                searchWindowComponent.refocusOnly()
        })
    }

    function hideWindow(resetAfterHide) {
        root.traceVisibility("launcher.hide-request")
        if (!root.bootComplete || !root.visible || root.isHiding)
            return
        ++root.visibilityRevision
        root.launcherPreviewFinished()
        root.traceVisibility("launcher.preview-end-sent")
        root.escPressed = resetAfterHide
        root.isShowing = false
        root.isHiding = true
        hideAnimation.restart()
        root.traceVisibility("launcher.hide-animation-started")
        hideTraceTimer.restart()
    }

    Timer {
        id: hideTraceTimer
        interval: 600
        onTriggered: root.traceVisibility("launcher.hide-after-600ms")
    }

    Shortcut {
        sequence: "Escape"
        context: Qt.WindowShortcut
        autoRepeat: false
        enabled: root.visible && root.active && root.bootComplete &&
                 !root.blockingModalVisible && !updateSuccessNotification.visible && !root.isHiding
        onActivated: {
            root.traceVisibility("launcher.escape-shortcut")
            if (searchModel.searchQuery.length > 0) {
                searchModel.clearSearch()
                searchWindowComponent.refocusOnly()
            } else {
                root.hideWindow(true)
            }
        }
    }

    // Click outside to close (no reset, just hide with animation)
    MouseArea {
        anchors.fill: parent
        onClicked: {
            root.hideWindow(false)
        }
    }
    
    // Temporarily ignore focus loss when middle-clicking to open URLs
    property bool ignoreFocusLoss: false
    
    // Timer to refocus window after browser opens
    Timer {
        id: refocusTimer
        interval: 150  // Short delay to let browser open
        onTriggered: {
            root.ignoreFocusLoss = false
            root.forceShowWindow()
        }
    }

    SearchWindow {
        id: searchWindowComponent
        anchors.centerIn: parent
        isLoading: root.isLoading
        loadingMessage: root.loadingMessage
        enabled: !root.blockingModalVisible && !updateSuccessNotification.visible
        onClose: {
            // ESC triggers reset + hide with animation
            root.hideWindow(true)
        }
        onRefocusNeeded: {
            // Set flag to ignore the focus loss that will happen
            root.ignoreFocusLoss = true
            refocusTimer.restart()
        }
        onChangeShortcutRequested: {
            root.shortcutTrigger = null
            shortcutDialog.openDialog(!hotkey.registered)
        }
    }
    
    // Update Dialog overlay - blocks mouse events when dialog is visible
    Item {
        id: updateDialogOverlay
        anchors.fill: parent
        visible: root.blockingModalVisible || updateSuccessNotification.visible
        z: 99

        Rectangle {
            x: searchWindowComponent.x
            y: searchWindowComponent.y
            width: searchWindowComponent.width
            height: searchWindowComponent.height
            radius: searchWindowComponent.radius
            color: settingsDialog.visible || shortcutDialog.visible ? "#99000000" : "transparent"
        }
        
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.AllButtons
            onClicked: (mouse) => { mouse.accepted = true }
            onPressed: (mouse) => { mouse.accepted = true }
            onReleased: (mouse) => { mouse.accepted = true }
            onWheel: (wheel) => { wheel.accepted = true }
        }
    }
    
    UpdateErrorDialog {
        id: updateErrorDialog
        anchors.centerIn: parent
        z: 104
        onRetryRequested: {
            root.manualUpdateCheck = true
            updateChecker.checkForUpdates()
        }
        onRejected: {
            root.manualUpdateCheck = false
            if (settingsDialog.visible)
                settingsDialog.focusCurrentPage()
            else
                searchWindowComponent.refocusOnly()
        }
    }

    // Update Dialog - centered overlay
    UpdateDialog {
        id: updateDialog
        onVisibleChanged: {
            if (visible && updateChecker.updateAvailable)
                root.promptedVersion = updateChecker.latestVersion
        }
        anchors.centerIn: parent
        z: 103
        
        onAccepted: {
            console.log("Update download started")
        }
        onRejected: {
            root.manualUpdateCheck = false
            console.log("Update postponed")
        }
        onSkipped: {
            console.log("Update skipped")
        }
    }

    SettingsDialog {
        id: settingsDialog
        anchors.centerIn: parent
        z: 100
        enabled: !shortcutDialog.visible && !updateDialog.visible && !updateErrorDialog.visible
        onEditShortcutRequested: function(shortcutType, trigger) {
            root.shortcutTrigger = trigger
            shortcutDialog.openDialog(false, shortcutType)
        }
        onClosed: searchWindowComponent.refocusOnly()
    }

    Rectangle {
        anchors.fill: settingsDialog
        radius: settingsDialog.radius
        color: "#99000000"
        visible: settingsDialog.visible && shortcutDialog.visible
        z: 101
        MouseArea { anchors.fill: parent }
    }

    ShortcutDialog {
        id: shortcutDialog
        anchors.centerIn: parent
        z: 102
        onClosed: {
            if (root.shortcutTrigger && root.shortcutTrigger.visible)
                root.shortcutTrigger.forceActiveFocus()
            else
                searchWindowComponent.refocusOnly()
            root.shortcutTrigger = null
        }
    }
    
    // Update Success Notification - shows after app is updated
    Rectangle {
        id: updateSuccessNotification
        property string newVersion: ""
        property bool closing: false
        
        anchors.centerIn: parent
        width: 350
        height: successColumn.height + 40
        radius: 14
        color: "#1a1a1a"
        visible: false
        opacity: 0
        scale: 0.97
        transformOrigin: Item.Center
        z: 100

        function showNotification(version) {
            newVersion = version
            closing = false
            visible = true
            successOpenAnimation.restart()
        }

        function dismiss() {
            if (!visible || closing)
                return
            closing = true
            successCloseAnimation.restart()
        }

        ParallelAnimation {
            id: successOpenAnimation
            NumberAnimation { target: updateSuccessNotification; property: "opacity"; from: 0; to: 1; duration: 150; easing.type: Easing.OutCubic }
            NumberAnimation { target: updateSuccessNotification; property: "scale"; from: 0.97; to: 1; duration: 180; easing.type: Easing.OutBack }
        }

        ParallelAnimation {
            id: successCloseAnimation
            NumberAnimation { target: updateSuccessNotification; property: "opacity"; to: 0; duration: 110; easing.type: Easing.InCubic }
            NumberAnimation { target: updateSuccessNotification; property: "scale"; to: 0.98; duration: 110; easing.type: Easing.InCubic }
            onFinished: {
                updateSuccessNotification.visible = false
                updateSuccessNotification.closing = false
                updateChecker.clearUpdateNotification()
            }
        }
        
        ColumnLayout {
            id: successColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 20
            spacing: 12
            
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                
                // Checkmark icon
                Rectangle {
                    width: 40
                    height: 40
                    radius: 20
                    color: "#09d7d0"
                    
                    Text {
                        anchors.centerIn: parent
                        text: "✓"
                        font.pixelSize: 20
                        font.bold: true
                        color: "#1a1a1a"
                    }
                }
                
                ColumnLayout {
                    spacing: 2
                    
                    Text {
                        text: "Update Complete!"
                        font.family: "Space Grotesk"
                        font.pixelSize: 18
                        font.weight: Font.Bold
                        color: "white"
                    }
                    
                    Text {
                        text: "Now running version " + updateSuccessNotification.newVersion
                        font.family: "Space Grotesk"
                        font.pixelSize: 13
                        color: "#09d7d0"
                    }
                }
            }
            
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 36
                Layout.topMargin: 8
                color: successOkMouse.containsMouse ? "#0bc5bf" : "#09d7d0"
                radius: 8
                scale: successOkMouse.pressed ? 0.98 : 1

                Behavior on color { ColorAnimation { duration: 120; easing.type: Easing.OutCubic } }
                Behavior on scale { NumberAnimation { duration: 80; easing.type: Easing.OutCubic } }
                
                Text {
                    anchors.centerIn: parent
                    text: "OK"
                    font.family: "Space Grotesk"
                    font.pixelSize: 14
                    font.weight: Font.Bold
                    color: "#1a1a1a"
                }
                
                MouseArea {
                    id: successOkMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: updateSuccessNotification.dismiss()
                }
            }
        }
    }

}
