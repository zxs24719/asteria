import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Dialogs

ApplicationWindow {
    id: window
    width: 1180
    height: 780
    minimumWidth: 320
    minimumHeight: 520
    property bool compact: width < 760
    property bool historySearchBarOpen: false
    property bool searchAllDirectConversations: false
    property bool archiveDateFilterBarOpen: false
    property url pendingUploadFile: ""
    property url pendingDownloadUrl: ""
    property string pendingKickNickname: ""
    property string pendingOmemoDevicePeer: ""
    property string pendingOmemoDeviceFingerprint: ""
    property string pendingOmemoDeviceKeyId: ""
    property string pendingOmemoTrustAction: ""
    property string activeInvitationRoom: ""
    property string editingMessageId: ""
    property bool editSubmissionPending: false
    visible: true
    title: qsTr("Asteria XMPP")
    color: window.appBackground
    LayoutMirroring.enabled: Qt.locale().textDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true

    Dialog {
        id: firstRunCredentialProviderDialog
        title: qsTr("Choose account password storage")
        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose
        onClosed: {
            if (!chat.connected)
                Qt.callLater(function() { loginDialog.open() })
        }
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 460)
        standardButtons: Dialog.NoButton
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }

        contentItem: ColumnLayout {
            spacing: 12

            Label {
                Layout.fillWidth: true
                text: qsTr("Asteria does not save account passwords by default. Choose whether it may use a passphrase-encrypted local vault, or whether passwords should never be saved.")
                color: window.ink
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Choosing the vault does not enable password saving. You must still opt in separately when signing in. The vault passphrase is requested for each operation and is never stored by Asteria.")
                color: window.muted
                wrapMode: Text.WordWrap
                font.pixelSize: 11
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Use passphrase-encrypted vault")
                onClicked: {
                    chat.setCredentialProvider("passphrase-vault")
                    firstRunCredentialProviderDialog.close()
                }
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Do not save account passwords")
                onClicked: {
                    chat.setCredentialProvider("disabled")
                    firstRunCredentialProviderDialog.close()
                }
            }
        }
    }

    SystemPalette {
        id: systemPalette
        colorGroup: SystemPalette.Active
    }
    property bool darkMode: systemPalette.window.hsvValue < 0.5
    property color appBackground: darkMode ? "#151922" : "#f4f6fb"
    property color ink: darkMode ? "#f1f3f7" : "#1f2937"
    property color muted: darkMode ? "#a5adbc" : "#718096"
    property color accent: darkMode ? "#9a90ff" : "#6658d3"
    property color panel: darkMode ? "#202530" : "#ffffff"
    property color border: darkMode ? "#3b4352" : "#e7eaf1"
    property color surface: darkMode ? "#2a303c" : "#f1f3f8"
    property color inputBackground: darkMode ? "#303746" : "#f4f5f9"
    property color accentSurface: darkMode ? "#37334f" : "#f0efff"
    property color successSurface: darkMode ? "#193b2c" : "#e7f7ed"
    property color warningSurface: darkMode ? "#44371e" : "#fff6df"
    property color successText: darkMode ? "#8bd6a8" : "#247b49"
    property color warningText: darkMode ? "#f1c875" : "#94630d"
    property color dangerText: darkMode ? "#ffb4a6" : "#9a3412"
    property color disabledSurface: darkMode ? "#4a5261" : "#c6c9d4"

    onActiveChanged: {
        if (active)
            Qt.callLater(function() { messageList.requestVisibleMarkerCheck() })
    }

    Connections {
        target: chat
        function onSelectedPeerChanged() {
            window.editingMessageId = ""
            window.editSubmissionPending = false
            chat.clearReplyTarget()
            composer.clear()
            window.historySearchBarOpen = false
            window.archiveDateFilterBarOpen = false
            historySearchField.text = ""
            chat.clearLocalHistorySearch()
            Qt.callLater(function() { messageList.requestVisibleMarkerCheck() })
        }
        function onSelectedIsRoomChanged() {
            if (chat.selectedIsRoom) {
                window.editingMessageId = ""
                window.editSubmissionPending = false
                chat.clearReplyTarget()
                composer.clear()
            }
        }
        function onMessageCorrectionFinished(messageId, success) {
            if (window.editingMessageId !== messageId)
                return
            window.editSubmissionPending = false
            if (success) {
                window.editingMessageId = ""
                composer.clear()
            }
        }
        function onConnectedChanged() {
            if (!chat.connected)
                window.editSubmissionPending = false
        }
        function onArchiveDateFiltersChanged() {
            archiveStartDateField.text = chat.archiveStartDate
            archiveEndDateField.text = chat.archiveEndDate
        }
        function onSendDisplayedMarkersEnabledChanged() {
            Qt.callLater(function() { messageList.requestVisibleMarkerCheck() })
        }
        function onDisplayedMarkerSent() {
            Qt.callLater(function() { messageList.requestVisibleMarkerCheck() })
        }
    }

    header: ToolBar {
        height: 66
        background: Rectangle { color: window.panel; border.color: window.border }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 22
            anchors.rightMargin: 22
            spacing: 14

            ToolButton {
                visible: window.compact
                text: "☰"
                font.pixelSize: 19
                onClicked: contactDrawer.open()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Show conversations")
            }
            Rectangle {
                width: 36; height: 36; radius: 12
                color: "#6658d3"
                Text { anchors.centerIn: parent; text: "✦"; color: "white"; font.pixelSize: 23 }
            }
            ColumnLayout {
                spacing: 0
                Label { text: qsTr("Asteria"); font.pixelSize: 19; font.bold: true; color: window.ink }
                Label { text: qsTr("An open XMPP space"); font.pixelSize: 11; color: window.muted }
            }
            Item { Layout.fillWidth: true }
            Rectangle {
                radius: 12; color: chat.connected ? window.successSurface : (chat.connecting ? window.warningSurface : window.surface)
                implicitWidth: stateLabel.implicitWidth + 24; implicitHeight: 32
                RowLayout {
                    anchors.centerIn: parent; spacing: 7
                    Rectangle { width: 7; height: 7; radius: 4; color: chat.connected ? "#299a58" : (chat.connecting ? "#d79a19" : "#9299a8") }
                    Label {
                        id: stateLabel
                        text: chat.connected ? qsTr("Connected") : (chat.connecting ? qsTr("Connecting") : qsTr("Offline"))
                        color: chat.connected ? window.successText : window.muted
                        font.pixelSize: 12; font.bold: true
                    }
                }
            }
            Rectangle {
                visible: chat.connected
                radius: 12
                color: chat.omemoReady ? window.successSurface : window.warningSurface
                implicitWidth: omemoStateLabel.implicitWidth + 24
                implicitHeight: 32
                RowLayout {
                    anchors.centerIn: parent
                    spacing: 7
                    Rectangle {
                        width: 7; height: 7; radius: 4
                        color: chat.omemoReady ? "#299a58" : "#d79a19"
                    }
                    Label {
                        id: omemoStateLabel
                        text: chat.omemoReady ? qsTr("OMEMO engine ready") : qsTr("OMEMO unavailable")
                        color: chat.omemoReady ? window.successText : window.warningText
                        font.pixelSize: 12
                        font.bold: true
                    }
                }
            }
            ToolButton {
                text: "▤"
                font.pixelSize: 19
                onClicked: roomDialog.open()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Join a group chat")
            }
            ToolButton {
                text: "⚙"
                font.pixelSize: 20
                onClicked: settingsPopup.open()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Settings")
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: 18
        spacing: 16

        Rectangle {
            visible: !window.compact
            Layout.preferredWidth: 300
            Layout.minimumWidth: 240
            Layout.fillHeight: true
            radius: 18
            color: window.panel
            border.color: window.border

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 17
                spacing: 13
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: qsTr("Conversations"); font.pixelSize: 17; font.bold: true; color: window.ink }
                    Item { Layout.fillWidth: true }
                    Label { text: chat.contacts.length; color: window.muted; font.pixelSize: 12 }
                }
                TextField {
                    id: filterField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Find a contact")
                    selectByMouse: true
                    leftPadding: 38
                    background: Rectangle { radius: 11; color: window.inputBackground; border.color: window.border }
                    Label { anchors.left: parent.left; anchors.leftMargin: 13; anchors.verticalCenter: parent.verticalCenter; text: "⌕"; color: window.muted; font.pixelSize: 20 }
                }
                ListView {
                    id: contactList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 5
                    model: chat.contacts.filter(function(jid) { return jid.toLowerCase().includes(filterField.text.toLowerCase()) })
                    delegate: Rectangle {
                        required property string modelData
                        readonly property var presenceInfo: chat.contactPresence[modelData] || ({state: "offline", summary: qsTr("Offline")})
                        width: contactList.width
                        height: 66
                        radius: 12
                        color: chat.selectedPeer === modelData ? window.accentSurface : "transparent"
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 9
                            anchors.rightMargin: 9
                            spacing: 10
                            Rectangle {
                                width: 38; height: 38; radius: 13
                                color: chat.selectedPeer === modelData ? (window.darkMode ? "#514a78" : "#dcd8ff") : window.surface
                                Label { anchors.centerIn: parent; text: modelData.length > 0 ? modelData.substring(0, 1).toUpperCase() : "?"; color: window.accent; font.bold: true }
                                Rectangle {
                                    width: 10; height: 10; radius: 5
                                    anchors.right: parent.right; anchors.bottom: parent.bottom
                                    color: presenceInfo.state === "offline" || presenceInfo.state === "invisible" ? "#9299a8"
                                         : presenceInfo.state === "dnd" ? "#d05b5b"
                                         : presenceInfo.state === "away" || presenceInfo.state === "xa" ? "#d79a19" : "#299a58"
                                    border.width: 1; border.color: "white"
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 3
                                Label { text: modelData; color: window.ink; font.pixelSize: 12; font.bold: chat.selectedPeer === modelData; elide: Text.ElideRight; Layout.fillWidth: true }
                                Label {
                                    text: presenceInfo.summary || qsTr("Offline")
                                    color: window.muted; font.pixelSize: 11
                                    elide: Text.ElideRight; Layout.fillWidth: true
                                }
                            }
                        }
                        MouseArea { anchors.fill: parent; onClicked: chat.selectContact(modelData) }
                    }
                    Label {
                        anchors.centerIn: parent
                        width: parent.width - 20
                        visible: contactList.count === 0
                        text: chat.contacts.length === 0 ? qsTr("Your contact list is empty. Start a conversation below.") : qsTr("No contacts match your search.")
                        color: window.muted; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter
                    }
                }
                Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
                Label { text: qsTr("Start a conversation"); font.bold: true; color: window.ink; font.pixelSize: 12 }
                RowLayout {
                    Layout.fillWidth: true
                    TextField {
                        id: newJid
                        Layout.fillWidth: true
                        placeholderText: "alice@example.org"
                        inputMethodHints: Qt.ImhEmailCharactersOnly
                        selectByMouse: true
                        onAccepted: { chat.startChat(text); text = "" }
                    }
                    Button {
                        id: startConversationButton
                        text: "+"
                        enabled: newJid.text.trim().length > 2
                        onClicked: { chat.startChat(newJid.text); newJid.text = "" }
                        background: Rectangle { radius: 10; color: parent.enabled ? window.accent : window.disabledSurface }
                        contentItem: Label { text: startConversationButton.text; color: "white"; font.pixelSize: 20; font.bold: true; horizontalAlignment: Text.AlignHCenter }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: 18
            color: window.panel
            border.color: window.border

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 18
                spacing: 12
                RowLayout {
                    Layout.fillWidth: true
                    ColumnLayout {
                        spacing: 2
                        Label {
                            text: chat.selectedPeer.length ? chat.selectedPeer : qsTr("Welcome to Asteria")
                            color: window.ink; font.pixelSize: 17; font.bold: true
                        }
                        Label {
                            text: chat.selectedPeer.length
                                  ? (chat.selectedIsRoom ? qsTr("Group chat")
                                     : (chat.contactPresence[chat.selectedPeer]
                                        ? chat.contactPresence[chat.selectedPeer].summary
                                        : qsTr("Offline")))
                                  : qsTr("A calmer home for open messaging")
                            color: window.muted; font.pixelSize: 11
                        }
                        Label {
                            visible: chat.selectedPeer.length > 0 && !chat.selectedIsRoom
                                     && chat.contactPresence[chat.selectedPeer]
                                     && chat.contactPresence[chat.selectedPeer].resourceCount > 0
                            text: chat.contactPresence[chat.selectedPeer]
                                  ? chat.contactPresence[chat.selectedPeer].resourceSummary : ""
                            color: window.muted; font.pixelSize: 9
                            elide: Text.ElideRight
                            Layout.maximumWidth: 420
                        }
                        Label {
                            visible: chat.carbonEnabled
                            text: qsTr("Multi-device message synchronisation enabled")
                            color: window.muted; font.pixelSize: 9
                        }
                        Label {
                            visible: chat.remoteComposing && chat.selectedPeer.length > 0
                                     && !chat.selectedIsRoom
                            text: qsTr("Typing…")
                            color: window.accent
                            font.pixelSize: 10
                        }
                        Label {
                            visible: chat.selectedPeer.length > 0
                            text: chat.omemoConversationStatus
                            color: window.muted
                            font.pixelSize: 9
                            wrapMode: Text.WordWrap
                            Layout.maximumWidth: 420
                        }
                    }
                    Item { Layout.fillWidth: true }
                    ToolButton {
                        visible: chat.connected && chat.selectedPeer.length > 0 && !chat.selectedIsRoom
                                 && chat.contactSubscriptions[chat.selectedPeer] !== "to"
                                 && chat.contactSubscriptions[chat.selectedPeer] !== "both"
                        text: "＋"
                        onClicked: chat.requestContactSubscription(chat.selectedPeer)
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Add this contact to your roster and request their presence")
                    }
                    ToolButton {
                        visible: chat.selectedPeer.length > 0 && !chat.selectedIsRoom
                        enabled: chat.connected && chat.omemoReady && !chat.omemoDevicesLoading
                        text: qsTr("Devices")
                        onClicked: {
                            chat.refreshOmemoDevices()
                            omemoDevicesDialog.open()
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Inspect this contact's OMEMO devices and trust levels")
                    }
                    ToolButton {
                        visible: chat.selectedIsRoom
                        text: "⚙"
                        onClicked: {
                            chat.refreshRoomState()
                            roomManagementDialog.open()
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Manage group chat")
                    }
                    ToolButton {
                        visible: chat.selectedIsRoom
                        text: "↪"
                        font.pixelSize: 20
                        onClicked: chat.leaveSelectedRoom()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Leave group chat")
                    }
                    ToolButton {
                        visible: chat.selectedPeer.length > 0 && !chat.selectedIsRoom
                        text: "⌕"
                        onClicked: {
                            window.historySearchBarOpen = !window.historySearchBarOpen
                            if (window.historySearchBarOpen) {
                                window.archiveDateFilterBarOpen = false
                                historySearchField.forceActiveFocus()
                            } else {
                                historySearchField.text = ""
                                window.searchAllDirectConversations = false
                                chat.clearLocalHistorySearch()
                            }
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Search local conversation history")
                    }
                    ToolButton {
                        visible: chat.connected && chat.selectedPeer.length > 0
                        text: "📅"
                        onClicked: {
                            window.archiveDateFilterBarOpen = !window.archiveDateFilterBarOpen
                            if (window.archiveDateFilterBarOpen) {
                                window.historySearchBarOpen = false
                                window.searchAllDirectConversations = false
                                historySearchField.text = ""
                                chat.clearLocalHistorySearch()
                                archiveStartDateField.forceActiveFocus()
                            }
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Filter archive history by UTC dates")
                    }
                    ToolButton {
                        text: chat.historyLoading ? "…" : (chat.historyHasMore ? "↑" : "↻")
                        font.pixelSize: 20
                        enabled: chat.connected && chat.selectedPeer.length > 0 && !chat.historyLoading
                        onClicked: {
                            if (chat.historyHasMore)
                                chat.loadOlderHistory()
                            else
                                chat.fetchArchivedHistory()
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: chat.historyHasMore
                            ? qsTr("Load older archive messages")
                            : qsTr("Load recent archive history")
                    }
                }
                Rectangle { Layout.fillWidth: true; height: 1; color: window.border }

                RowLayout {
                    Layout.fillWidth: true
                    visible: window.historySearchBarOpen && chat.selectedPeer.length > 0
                    TextField {
                        id: historySearchField
                        Layout.fillWidth: true
                        placeholderText: qsTr("Search messages and shared links")
                        selectByMouse: true
                        onAccepted: chat.searchLocalHistory(text, window.searchAllDirectConversations)
                    }
                    Button {
                        text: qsTr("Search")
                        enabled: historySearchField.text.trim().length > 0
                        onClicked: chat.searchLocalHistory(historySearchField.text, window.searchAllDirectConversations)
                    }
                    ToolButton {
                        text: "×"
                        onClicked: {
                            historySearchField.text = ""
                            chat.clearLocalHistorySearch()
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Clear search")
                    }
                }

                CheckBox {
                    visible: window.historySearchBarOpen && chat.selectedPeer.length > 0
                    text: qsTr("Search all direct conversations in this account")
                    checked: window.searchAllDirectConversations
                    onToggled: window.searchAllDirectConversations = checked
                }

                Label {
                    Layout.fillWidth: true
                    visible: chat.historySearchActive
                    text: chat.historySearchAcrossConversations
                        ? qsTr("Results are limited to this account’s local direct-conversation history. Select a result to open that conversation.")
                        : qsTr("Select a result to view the surrounding conversation.")
                    color: window.muted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: window.archiveDateFilterBarOpen && chat.selectedPeer.length > 0
                    spacing: 6
                    GridLayout {
                        Layout.fillWidth: true
                        columns: window.compact ? 1 : 2
                        columnSpacing: 8
                        TextField {
                            id: archiveStartDateField
                            Layout.fillWidth: true
                            text: chat.archiveStartDate
                            placeholderText: qsTr("Start date (YYYY-MM-DD)")
                            selectByMouse: true
                            inputMethodHints: Qt.ImhDate
                        }
                        TextField {
                            id: archiveEndDateField
                            Layout.fillWidth: true
                            text: chat.archiveEndDate
                            placeholderText: qsTr("End date (YYYY-MM-DD)")
                            selectByMouse: true
                            inputMethodHints: Qt.ImhDate
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Dates use UTC and include both full days. Leave either field blank for an open boundary.")
                        color: window.muted
                        wrapMode: Text.WordWrap
                        font.pixelSize: 10
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Button {
                            text: qsTr("Apply date range")
                            enabled: chat.connected && !chat.historyLoading
                            onClicked: chat.fetchArchivedHistoryForRange(
                                           archiveStartDateField.text, archiveEndDateField.text)
                        }
                        Button {
                            text: qsTr("Clear date range")
                            enabled: chat.connected && !chat.historyLoading
                            onClicked: chat.fetchArchivedHistory()
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: chat.historyContextActive
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Showing the conversation around a search result")
                        color: window.muted
                        font.pixelSize: 10
                        wrapMode: Text.WordWrap
                    }
                    Button {
                        text: qsTr("Return to recent messages")
                        onClicked: chat.returnToRecentHistory()
                    }
                }

                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: chat.selectedPeer.length === 0
                    ColumnLayout {
                        anchors.centerIn: parent
                        spacing: 10
                        Rectangle {
                            Layout.alignment: Qt.AlignHCenter
                            width: 82; height: 82; radius: 28; color: window.accentSurface
                            Label { anchors.centerIn: parent; text: "✦"; color: window.accent; font.pixelSize: 44 }
                        }
                        Label { Layout.alignment: Qt.AlignHCenter; text: qsTr("A little more connected."); color: window.ink; font.pixelSize: 19; font.bold: true }
                        Label {
                            Layout.maximumWidth: 340
                            Layout.alignment: Qt.AlignHCenter
                            text: qsTr("Choose a contact or enter a JID to begin. Your conversations use the open XMPP network.")
                            color: window.muted; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter
                        }
                    }
                }

                ListView {
                    id: messageList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: chat.selectedPeer.length > 0
                    clip: true
                    spacing: 11
                    model: chat.historySearchActive ? chat.historySearchResults : chat.messages
                    signal requestVisibleMarkerCheck()
                    onCountChanged: {
                        positionViewAtEnd()
                        Qt.callLater(function() { requestVisibleMarkerCheck() })
                    }
                    onContentYChanged: Qt.callLater(function() { requestVisibleMarkerCheck() })
                    onHeightChanged: Qt.callLater(function() { requestVisibleMarkerCheck() })
                    delegate: RowLayout {
                        id: messageDelegate
                        required property string from
                        required property string body
                        required property string time
                        required property bool outgoing
                        required property bool delivered
                        required property string messageStatus
                        required property string failureReason
                        required property string encryptionState
                        required property bool edited
                        required property bool canCorrect
                        required property string replyToId
                        required property string replyToJid
                        required property string replyPreview
                        required property bool archived
                        required property string outOfBandUrl
                        required property string messageId
                        required property string markerId
                        required property bool markable
                        required property bool displayed
                        required property bool markerSent
                        required property var historyRowId
                        required property string conversationJid
                        function shouldSendDisplayedMarker() {
                            const intersectsViewport = y + height > messageList.contentY
                                && y < messageList.contentY + messageList.height
                            return window.active && messageList.visible && !chat.historySearchActive
                                && intersectsViewport && !outgoing && !archived && markable && !markerSent
                                && markerId.length > 0 && chat.sendDisplayedMarkersEnabled
                        }
                        function markIfVisible() {
                            if (shouldSendDisplayedMarker())
                                chat.markMessageDisplayed(from, messageId, markerId)
                        }
                        Component.onCompleted: Qt.callLater(function() { markIfVisible() })
                        onYChanged: markIfVisible()
                        onHeightChanged: markIfVisible()
                        onMessageIdChanged: Qt.callLater(function() { markIfVisible() })
                        Connections {
                            target: messageList
                            function onRequestVisibleMarkerCheck() {
                                messageDelegate.markIfVisible()
                            }
                        }
                        width: messageList.width
                        layoutDirection: outgoing ? Qt.RightToLeft : Qt.LeftToRight
                        spacing: 8
                        Rectangle {
                            Layout.maximumWidth: Math.min(messageList.width * 0.76, 560)
                            Layout.preferredWidth: Math.min(messageText.implicitWidth + 28, Math.min(messageList.width * 0.76, 560))
                            Layout.minimumWidth: 84
                            implicitHeight: bubbleColumn.implicitHeight + 20
                            radius: 15
                            color: outgoing ? window.accent : window.surface
                            ColumnLayout {
                                id: bubbleColumn
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 5
                                Text {
                                    Layout.fillWidth: true
                                    visible: chat.historySearchAcrossConversations
                                    text: conversationJid
                                    color: outgoing ? (window.darkMode ? "#e7e3ff" : "#dedbff") : window.accent
                                    font.pixelSize: 10
                                    font.bold: true
                                    textFormat: Text.PlainText
                                }
                                ColumnLayout {
                                    visible: replyToId.length > 0
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        text: replyToJid.length > 0
                                            ? qsTr("Reply to %1").arg(replyToJid) : qsTr("Reply")
                                        color: outgoing ? "#dedbff" : window.accent
                                        font.pixelSize: 10
                                        font.bold: true
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: replyPreview.length > 0
                                            ? replyPreview : qsTr("Referenced message is not in local history")
                                        color: outgoing ? (window.darkMode ? "#e7e3ff" : "#dedbff") : window.muted
                                        font.pixelSize: 11
                                        maximumLineCount: 2
                                        elide: Text.ElideRight
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                    }
                                }
                                TextEdit {
                                    id: messageText
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: Math.max(implicitHeight, contentHeight)
                                    text: body
                                    color: outgoing ? "#ffffff" : window.ink
                                    wrapMode: TextEdit.Wrap
                                    font.pixelSize: 14
                                    textFormat: TextEdit.PlainText
                                    readOnly: true
                                    selectByMouse: true
                                    persistentSelection: true
                                    activeFocusOnPress: true
                                    TapHandler {
                                        acceptedButtons: Qt.RightButton
                                        onTapped: messageContextMenu.popup()
                                    }
                                    Menu {
                                        id: messageContextMenu
                                        MenuItem {
                                            text: qsTr("Copy message")
                                            onTriggered: {
                                                const hadSelection = messageText.selectedText.length > 0
                                                if (!hadSelection)
                                                    messageText.selectAll()
                                                messageText.copy()
                                                if (!hadSelection)
                                                    messageText.deselect()
                                            }
                                        }
                                    }
                                }
                                Button {
                                    visible: chat.historySearchActive
                                    text: qsTr("Open in conversation")
                                    Layout.alignment: Qt.AlignLeft
                                    onClicked: {
                                        const targetRow = chat.openLocalHistorySearchResult(historyRowId)
                                        if (targetRow >= 0)
                                            Qt.callLater(function() {
                                                messageList.positionViewAtIndex(targetRow, ListView.Center)
                                            })
                                    }
                                }
                                Button {
                                    visible: canCorrect && !chat.selectedIsRoom && !chat.historySearchActive
                                        && !chat.historyContextActive && !chat.replyTargetActive
                                        && window.editingMessageId.length === 0
                                    enabled: chat.connected && chat.omemoReady
                                        && !window.editSubmissionPending
                                    text: qsTr("Edit")
                                    Layout.alignment: Qt.AlignLeft
                                    onClicked: {
                                        chat.clearReplyTarget()
                                        window.editingMessageId = messageId
                                        composer.text = body
                                        composer.forceActiveFocus()
                                    }
                                }
                                Button {
                                    visible: !chat.selectedIsRoom && !chat.historySearchActive
                                        && !chat.historyContextActive && outOfBandUrl.length === 0
                                        && messageId.length > 0 && messageStatus !== "failed"
                                        && messageStatus !== "queued" && messageStatus !== "sending"
                                        && encryptionState !== "decryption-failed"
                                        && window.editingMessageId.length === 0
                                    text: qsTr("Reply")
                                    Layout.alignment: Qt.AlignLeft
                                    onClicked: {
                                        window.editingMessageId = ""
                                        window.editSubmissionPending = false
                                        if (chat.beginReply(messageId))
                                            composer.forceActiveFocus()
                                    }
                                }
                                Label {
                                    visible: edited
                                    text: qsTr("Edited")
                                    color: outgoing ? "#dedbff" : window.muted
                                    font.pixelSize: 10
                                }
                                Button {
                                    visible: outgoing && messageStatus === "failed"
                                    text: qsTr("Retry")
                                    Layout.alignment: Qt.AlignLeft
                                    onClicked: chat.retryMessage(messageId)
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: true
                                    text: encryptionState === "omemo" ? qsTr("OMEMO encrypted")
                                          : encryptionState === "pending" ? qsTr("Waiting for OMEMO")
                                          : encryptionState === "not-encrypted" ? qsTr("Not end-to-end encrypted")
                                          : encryptionState === "decryption-failed" ? qsTr("OMEMO decryption failed")
                                          : encryptionState === "encryption-failed" ? qsTr("OMEMO encryption failed")
                                          : encryptionState === "other-encryption" ? qsTr("Other encryption method")
                                          : qsTr("Encryption state unknown")
                                    color: outgoing ? "#dedbff" : window.muted
                                    font.pixelSize: 10
                                    wrapMode: Text.WordWrap
                                }
                                Label {
                                    visible: failureReason.length > 0 && (!outgoing || messageStatus === "failed")
                                    Layout.fillWidth: true
                                    text: failureReason
                                    wrapMode: Text.WordWrap
                                    maximumLineCount: 4
                                    elide: Text.ElideRight
                                    color: outgoing ? "#ffe3e3" : window.dangerText
                                    font.pixelSize: 11
                                }
                                Button {
                                    visible: outOfBandUrl.toLowerCase().startsWith("https://")
                                    text: qsTr("Save file…")
                                    Layout.alignment: Qt.AlignLeft
                                    onClicked: {
                                        window.pendingDownloadUrl = outOfBandUrl
                                        downloadConfirmDialog.open()
                                    }
                                }
                                Label {
                                    Layout.alignment: Qt.AlignRight
                                    text: time + (outgoing
                                        ? (displayed ? "  ✓✓✓"
                                           : messageStatus === "delivered" ? "  ✓✓"
                                           : messageStatus === "sent" ? "  ✓"
                                           : messageStatus === "sending" ? "  " + qsTr("Sending")
                                           : messageStatus === "queued" ? "  " + qsTr("Queued")
                                           : messageStatus === "failed" ? "  " + qsTr("Failed")
                                           : "")
                                        : "")
                                    color: outgoing ? "#dedbff" : window.muted
                                    font.pixelSize: 10
                                }
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }
                    Label {
                        anchors.centerIn: parent
                        visible: messageList.count === 0
                        text: chat.historySearchActive
                              ? qsTr("No matching messages in local history.")
                              : qsTr("No messages here yet. Say hello 👋")
                        color: window.muted
                    }
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
                RowLayout {
                    Layout.fillWidth: true
                    visible: chat.downloading
                    ProgressBar {
                        Layout.fillWidth: true
                        indeterminate: chat.downloadProgress <= 0
                        value: chat.downloadProgress
                    }
                    Button {
                        text: qsTr("Cancel download")
                        onClicked: chat.cancelFileDownload()
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: chat.uploading
                    ProgressBar {
                        Layout.fillWidth: true
                        value: chat.uploadProgress
                    }
                    Button {
                        text: qsTr("Cancel upload")
                        onClicked: chat.cancelFileUpload()
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: chat.selectedPeer.length > 0
                    ToolButton {
                        text: "📎"
                        enabled: chat.connected && !chat.uploading
                        onClicked: attachmentDialog.open()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Upload a file")
                    }
                    Label {
                        visible: chat.replyTargetActive
                        text: qsTr("Replying: %1").arg(chat.replyTargetPreview)
                        Layout.maximumWidth: 150
                        elide: Text.ElideRight
                        color: window.accent
                        font.pixelSize: 11
                    }
                    ToolButton {
                        visible: chat.replyTargetActive
                        text: "×"
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Cancel reply")
                        onClicked: chat.clearReplyTarget()
                    }
                    TextArea {
                        id: composer
                        Layout.fillWidth: true
                        Layout.minimumHeight: 48
                        Layout.maximumHeight: 112
                        placeholderText: window.editingMessageId.length > 0
                            ? qsTr("Correct your last message…")
                            : chat.replyTargetActive
                                ? qsTr("Reply to %1…").arg(chat.replyTargetSender)
                                : qsTr("Write a message…")
                        wrapMode: TextEdit.Wrap
                        selectByMouse: true
                        background: Rectangle { radius: 13; color: window.surface; border.color: window.border }
                        onTextChanged: {
                            if (text.length > 0)
                                chat.notifyComposing()
                            else
                                chat.notifyActive()
                        }
                        onActiveFocusChanged: {
                            if (!activeFocus)
                                chat.notifyActive()
                        }
                        Keys.onPressed: function(event) {
                            if (event.key === Qt.Key_Return && !(event.modifiers & Qt.ShiftModifier)) {
                                event.accepted = true
                                if (window.editingMessageId.length > 0) {
                                    if (!window.editSubmissionPending) {
                                        window.editSubmissionPending = true
                                        if (!chat.editMessage(window.editingMessageId, text))
                                            window.editSubmissionPending = false
                                    }
                                } else if (chat.sendMessage(text)) text = ""
                            }
                        }
                    }
                    Button {
                        visible: window.editingMessageId.length > 0
                        text: qsTr("Cancel")
                        enabled: !window.editSubmissionPending
                        onClicked: {
                            window.editingMessageId = ""
                            composer.clear()
                            composer.forceActiveFocus()
                        }
                    }
                    Button {
                        id: sendMessageButton
                        text: window.editingMessageId.length > 0 ? qsTr("Save edit") : qsTr("Send")
                        enabled: !window.editSubmissionPending
                            && composer.text.trim().length > 0 && (window.editingMessageId.length > 0
                            ? chat.connected && chat.omemoReady
                            : (chat.connected || (!chat.selectedIsRoom && !chat.isKnownRoomJid(chat.selectedPeer) && chat.ownJid.length > 0)))
                        Layout.preferredHeight: 48
                        onClicked: {
                            if (window.editingMessageId.length > 0) {
                                if (!window.editSubmissionPending) {
                                    window.editSubmissionPending = true
                                    if (!chat.editMessage(window.editingMessageId, composer.text))
                                        window.editSubmissionPending = false
                                }
                            } else if (chat.sendMessage(composer.text)) {
                                composer.clear()
                            }
                        }
                        background: Rectangle { radius: 12; color: parent.enabled ? window.accent : window.disabledSurface }
                        contentItem: Label { text: sendMessageButton.text; color: "white"; font.bold: true; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: chat.selectedPeer.length > 0 && !chat.selectedIsRoom
                        && window.editingMessageId.length === 0
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Allow unencrypted messages in this conversation")
                        color: window.ink
                        wrapMode: Text.WordWrap
                    }
                    Switch {
                        checked: chat.selectedChatUnencryptedSendingEnabled
                        onToggled: chat.setSelectedChatUnencryptedSendingEnabled(checked)
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Enable sending without end-to-end encryption for this conversation")
                    }
                }
                Label {
                    Layout.fillWidth: true
                    visible: chat.selectedChatUnencryptedSendingEnabled && !chat.selectedIsRoom
                    text: qsTr("Warning: Messages in this conversation will not be end-to-end encrypted. The XMPP service and other intermediaries may be able to read them.")
                    color: window.dangerText
                    wrapMode: Text.WordWrap
                    font.pixelSize: 11
                }
                Label {
                    Layout.fillWidth: true
                    text: chat.status
                    color: window.muted
                    font.pixelSize: 10
                    elide: Text.ElideRight
                }
            }
        }
    }

    Drawer {
        id: contactDrawer
        edge: Qt.LeftEdge
        width: Math.min(window.width * 0.88, 340)
        height: window.height
        modal: true
        background: Rectangle { color: window.panel }
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            spacing: 12
            Label { text: qsTr("Conversations"); font.pixelSize: 18; font.bold: true; color: window.ink }
            TextField {
                id: drawerJid
                Layout.fillWidth: true
                placeholderText: "alice@example.org"
                selectByMouse: true
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Start a conversation")
                enabled: drawerJid.text.trim().length > 2
                onClicked: { chat.startChat(drawerJid.text); drawerJid.text = ""; contactDrawer.close() }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 5
                model: chat.contacts
                delegate: ItemDelegate {
                    required property string modelData
                    width: ListView.view.width
                    text: modelData
                    highlighted: chat.selectedPeer === modelData
                    onClicked: { chat.selectContact(modelData); contactDrawer.close() }
                }
            }
        }
    }

    Popup {
        id: settingsPopup
        x: Math.max(12, window.width - width - 22)
        y: 58
        width: 320
        height: Math.min(window.height - 76, 620)
        padding: 18
        modal: false
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { color: window.panel; radius: 15; border.color: window.border }
        contentItem: ScrollView {
            id: settingsScrollView
            clip: true
            contentWidth: availableWidth
            ColumnLayout {
                id: settingsColumn
                width: settingsScrollView.availableWidth
                spacing: 12
            Label { text: qsTr("Preferences"); font.pixelSize: 16; font.bold: true; color: window.ink }
            Label { text: qsTr("Your availability"); color: window.muted; font.pixelSize: 12 }
            ComboBox {
                id: ownPresencePicker
                Layout.fillWidth: true
                model: [
                    {label: qsTr("Available"), code: "online"},
                    {label: qsTr("Free to chat"), code: "chat"},
                    {label: qsTr("Away"), code: "away"},
                    {label: qsTr("Extended away"), code: "xa"},
                    {label: qsTr("Do not disturb"), code: "dnd"}
                ]
                textRole: "label"
                valueRole: "code"
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(chat.ownPresenceStatus))
            }
            TextField {
                id: ownPresenceTextField
                Layout.fillWidth: true
                placeholderText: qsTr("Optional status message")
                text: chat.ownPresenceText
                selectByMouse: true
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Update availability")
                enabled: chat.connected
                onClicked: chat.setOwnPresence(ownPresencePicker.currentValue, ownPresenceTextField.text)
            }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Send displayed markers")
                    color: window.ink
                    wrapMode: Text.WordWrap
                }
                Switch {
                    checked: chat.sendDisplayedMarkersEnabled
                    onToggled: chat.setSendDisplayedMarkersEnabled(checked)
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Let contacts know when their messages are visible in the open conversation")
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Displayed markers are off until you enable them. They are sent only for visible direct messages.")
                color: window.muted
                wrapMode: Text.WordWrap
                font.pixelSize: 10
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Share operating system information")
                    color: window.ink
                    wrapMode: Text.WordWrap
                }
                Switch {
                    checked: chat.shareOperatingSystemInfo
                    onToggled: chat.setShareOperatingSystemInfo(checked)
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Include the operating system name and version in XEP-0092 software-version replies")
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Off by default. Asteria and its application version remain identifiable; the operating system is omitted from software-version replies unless you enable this.")
                color: window.muted
                wrapMode: Text.WordWrap
                font.pixelSize: 10
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Reconnect automatically")
                    color: window.ink
                    wrapMode: Text.WordWrap
                }
                Switch {
                    checked: chat.automaticReconnectEnabled
                    onToggled: chat.setAutomaticReconnectEnabled(checked)
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Allow QXmpp to retry after an unexpected connection loss")
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Enabled by default. This preference is applied the next time you connect to an account. Disconnecting manually does not start a new connection.")
                color: window.muted
                wrapMode: Text.WordWrap
                font.pixelSize: 10
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Presence requests (%1)").arg(chat.subscriptionRequests.length)
                enabled: chat.connected && chat.subscriptionRequests.length > 0
                onClicked: { settingsPopup.close(); subscriptionRequestsDialog.open() }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
            Label { text: qsTr("Local history retention"); color: window.muted; font.pixelSize: 12 }
            ComboBox {
                id: historyRetentionPicker
                Layout.fillWidth: true
                model: [
                    {label: qsTr("Keep all messages"), days: 0},
                    {label: qsTr("Keep 30 days"), days: 30},
                    {label: qsTr("Keep 90 days"), days: 90},
                    {label: qsTr("Keep one year"), days: 365}
                ]
                textRole: "label"
                valueRole: "days"
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(chat.historyRetentionDays))
                onActivated: chat.setHistoryRetentionDays(currentValue)
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Undelivered outgoing messages are retained even after the selected period.")
                color: window.muted
                wrapMode: Text.WordWrap
                font.pixelSize: 10
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
            Label { text: qsTr("Scheduled history backups"); color: window.muted; font.pixelSize: 12 }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Enable weekly backups")
                    color: window.ink
                    wrapMode: Text.WordWrap
                }
                Switch {
                    enabled: chat.scheduledHistoryBackupDirectory.length > 0
                    checked: chat.scheduledHistoryBackupEnabled
                    onToggled: chat.setScheduledHistoryBackupEnabled(checked)
                }
            }
            Button {
                Layout.fillWidth: true
                text: chat.scheduledHistoryBackupDirectory.length > 0
                    ? qsTr("Change backup folder…")
                    : qsTr("Choose backup folder…")
                onClicked: { settingsPopup.close(); historyBackupFolderDialog.open() }
            }
            Label {
                Layout.fillWidth: true
                text: chat.scheduledHistoryBackupDirectory.length > 0
                    ? chat.scheduledHistoryBackupDirectory
                    : qsTr("No backup folder selected")
                color: window.muted
                wrapMode: Text.WrapAnywhere
                font.pixelSize: 10
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Off by default. When enabled, a plain-text JSON Lines backup is made at most once every seven days while Asteria is running and the account is connected. The eight newest backups per account are retained.")
                color: window.muted
                wrapMode: Text.WordWrap
                font.pixelSize: 10
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Export local history…")
                enabled: chat.ownJid.length > 0
                onClicked: { settingsPopup.close(); historyExportDialog.open() }
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Import local history…")
                enabled: chat.ownJid.length > 0
                onClicked: { settingsPopup.close(); historyImportDialog.open() }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("JSON Lines exports contain message text and contact JIDs. Imports merge into the currently signed-in account; protect backup files and review imported pending messages before retrying them.")
                color: window.muted
                wrapMode: Text.WordWrap
                font.pixelSize: 10
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
            Label { text: qsTr("Interface language"); color: window.muted; font.pixelSize: 12 }
            ComboBox {
                id: languagePicker
                Layout.fillWidth: true
                model: chat.languages
                textRole: "name"
                valueRole: "code"
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(chat.language))
                onActivated: chat.setLanguage(currentValue)
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("A language may be selectable before its translation is contributed. Untranslated text falls back to English.")
                color: window.muted; wrapMode: Text.WordWrap; font.pixelSize: 11
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Join a group chat")
                enabled: chat.connected
                onClicked: { settingsPopup.close(); roomDialog.open() }
            }
            Button {
                Layout.fillWidth: true
                text: chat.connected ? qsTr("Disconnect account") : qsTr("Account sign-in")
                onClicked: {
                    settingsPopup.close()
                    if (chat.connected) chat.disconnectAccount()
                    else loginDialog.open()
                }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
            Label { text: qsTr("Account password storage"); color: window.muted; font.pixelSize: 12 }
            ComboBox {
                id: credentialProviderPicker
                Layout.fillWidth: true
                model: chat.systemKeyringSupported
                    ? [
                        {label: qsTr("Secret Service (desktop keyring / KeePassXC)"), code: "system-keyring"},
                        {label: qsTr("Passphrase-encrypted vault"), code: "passphrase-vault"},
                        {label: qsTr("Do not save passwords"), code: "disabled"}
                    ]
                    : [
                        {label: qsTr("Passphrase-encrypted vault"), code: "passphrase-vault"},
                        {label: qsTr("Do not save passwords"), code: "disabled"}
                    ]
                textRole: "label"
                valueRole: "code"
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(chat.credentialProvider))
                onActivated: chat.setCredentialProvider(currentValue)
            }
            Connections {
                target: chat
                function onCredentialProviderChanged() {
                    credentialProviderPicker.currentIndex = Math.max(
                        0, credentialProviderPicker.indexOfValue(chat.credentialProvider))
                }
            }
            Label {
                Layout.fillWidth: true
                visible: chat.credentialProvider === "system-keyring"
                text: qsTr("Secret Service collection / KeePassXC database")
                color: window.muted; font.pixelSize: 12
            }
            ComboBox {
                id: secretServiceCollectionPicker
                Layout.fillWidth: true
                visible: chat.credentialProvider === "system-keyring"
                enabled: !chat.secretServiceCollectionsLoading
                model: chat.secretServiceCollections
                textRole: "label"
                valueRole: "objectPath"
                Component.onCompleted: currentIndex = Math.max(
                    0, indexOfValue(chat.secretServiceCollectionPath))
                onActivated: chat.setSecretServiceCollectionPath(currentValue)
            }
            Label {
                Layout.fillWidth: true
                visible: chat.credentialProvider === "system-keyring"
                text: qsTr("KeePassXC exposes one Secret Service collection per open database. Select the database here; configure the exposed group in KeePassXC.")
                color: window.muted; wrapMode: Text.WordWrap; font.pixelSize: 10
            }
            RowLayout {
                Layout.fillWidth: true
                visible: chat.credentialProvider === "system-keyring"
                Label {
                    Layout.fillWidth: true
                    text: chat.secretServiceCollectionsLoading
                        ? qsTr("Loading Secret Service collections…")
                        : qsTr("The selected collection is used for saved-password reads, writes, removals and migration.")
                    color: window.muted; wrapMode: Text.WordWrap; font.pixelSize: 10
                }
                Button {
                    text: qsTr("Refresh")
                    enabled: !chat.secretServiceCollectionsLoading
                    onClicked: chat.refreshSecretServiceCollections()
                }
            }
            Connections {
                target: chat
                function onSecretServiceCollectionsChanged() {
                    secretServiceCollectionPicker.currentIndex = Math.max(
                        0, secretServiceCollectionPicker.indexOfValue(chat.secretServiceCollectionPath))
                }
                function onSecretServiceCollectionPathChanged() {
                    secretServiceCollectionPicker.currentIndex = Math.max(
                        0, secretServiceCollectionPicker.indexOfValue(chat.secretServiceCollectionPath))
                }
            }
            Label {
                Layout.fillWidth: true
                text: chat.credentialProvider === "system-keyring"
                    ? qsTr("The selected Secret Service collection is used only after you opt in. Provider errors never trigger a plaintext fallback.")
                    : chat.credentialProvider === "passphrase-vault"
                        ? qsTr("The vault is encrypted with libsodium. Its passphrase is requested when saving or loading a password and is never stored in Asteria settings.")
                        : qsTr("Account passwords are not persisted.")
                color: window.muted; wrapMode: Text.WordWrap; font.pixelSize: 10
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Changing providers manually does not move existing credentials. While connected, migrate saved passwords for known accounts from local history and the most recently used account.")
                color: window.muted; wrapMode: Text.WordWrap; font.pixelSize: 10
            }
            Button {
                Layout.fillWidth: true
                visible: chat.connected && chat.rememberAccountPassword
                    && chat.systemKeyringSupported
                    && chat.credentialProvider !== "disabled"
                text: qsTr("Migrate saved passwords…")
                onClicked: {
                    settingsPopup.close()
                    migrateCredentialDialog.open()
                }
            }
            Button {
                Layout.fillWidth: true
                visible: chat.credentialProvider === "passphrase-vault" && chat.credentialVaultExists
                text: qsTr("Change vault passphrase…")
                onClicked: {
                    settingsPopup.close()
                    changeVaultPassphraseDialog.open()
                }
            }
            }
        }
    }

    Dialog {
        id: migrateCredentialDialog
        title: qsTr("Migrate saved account passwords")
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 430)
        standardButtons: Dialog.NoButton
        property string operationStatus: ""
        property bool migrationInProgress: false
        property bool sourceIsVault: chat.credentialProvider === "passphrase-vault"
        property bool targetIsVault: chat.credentialProvider === "system-keyring"
        property bool targetVaultIsNew: targetIsVault && !chat.credentialVaultExists
        property string sourceProviderLabel: sourceIsVault
            ? qsTr("passphrase-encrypted vault") : qsTr("Secret Service provider")
        property string targetProviderLabel: targetIsVault
            ? qsTr("passphrase-encrypted vault") : qsTr("Secret Service provider")
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }
        onOpened: {
            sourceVaultPassphraseField.clear()
            targetVaultPassphraseField.clear()
            targetVaultConfirmationField.clear()
            operationStatus = ""
            migrationInProgress = false
        }
        onClosed: {
            sourceVaultPassphraseField.clear()
            targetVaultPassphraseField.clear()
            targetVaultConfirmationField.clear()
        }
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: qsTr("Move any saved passwords for %1 known accounts from %2 to %3. Accounts without a source password are skipped. A different password already stored at the destination is never overwritten.")
                    .arg(chat.knownAccountCount).arg(migrateCredentialDialog.sourceProviderLabel)
                    .arg(migrateCredentialDialog.targetProviderLabel)
                color: window.muted
                wrapMode: Text.WordWrap
            }
            TextField {
                id: sourceVaultPassphraseField
                Layout.fillWidth: true
                visible: migrateCredentialDialog.sourceIsVault
                placeholderText: qsTr("Current source vault passphrase")
                echoMode: TextInput.Password
                selectByMouse: true
            }
            TextField {
                id: targetVaultPassphraseField
                Layout.fillWidth: true
                visible: migrateCredentialDialog.targetIsVault
                placeholderText: migrateCredentialDialog.targetVaultIsNew
                    ? qsTr("New destination vault passphrase (at least 12 bytes)")
                    : qsTr("Destination vault passphrase")
                echoMode: TextInput.Password
                selectByMouse: true
            }
            TextField {
                id: targetVaultConfirmationField
                Layout.fillWidth: true
                visible: migrateCredentialDialog.targetVaultIsNew
                placeholderText: qsTr("Confirm destination vault passphrase")
                echoMode: TextInput.Password
                selectByMouse: true
            }
            Label {
                Layout.fillWidth: true
                visible: operationStatus.length > 0
                text: operationStatus
                color: operationStatus.startsWith(qsTr("Migrated"))
                    ? "#2f7d55" : window.muted
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Cancel")
                    enabled: !migrateCredentialDialog.migrationInProgress
                    onClicked: migrateCredentialDialog.close()
                }
                Button {
                    text: qsTr("Migrate passwords")
                    enabled: !migrateCredentialDialog.migrationInProgress
                        && (!migrateCredentialDialog.sourceIsVault
                            || sourceVaultPassphraseField.text.length >= 12)
                        && (!migrateCredentialDialog.targetIsVault
                            || (targetVaultPassphraseField.text.length >= 12
                                && (!migrateCredentialDialog.targetVaultIsNew
                                    || targetVaultPassphraseField.text
                                        === targetVaultConfirmationField.text)))
                    onClicked: {
                        migrateCredentialDialog.migrationInProgress = true
                        operationStatus = qsTr("Migrating saved account passwords…")
                        chat.migrateRememberedAccountPasswords(
                            sourceVaultPassphraseField.text,
                            targetVaultPassphraseField.text,
                            targetVaultConfirmationField.text)
                        sourceVaultPassphraseField.clear()
                        targetVaultPassphraseField.clear()
                        targetVaultConfirmationField.clear()
                    }
                }
            }
        }
        Connections {
            target: chat
            function onSecretStorageOperationFinished(operation, jid, success, error) {
                if (operation !== "migrate")
                    return
                migrateCredentialDialog.migrationInProgress = false
                migrateCredentialDialog.operationStatus = success
                    ? qsTr("Migrated saved account passwords successfully.")
                    : qsTr("Could not migrate saved account passwords: %1").arg(error)
            }
        }
    }

    Dialog {
        id: changeVaultPassphraseDialog
        title: qsTr("Change vault passphrase")
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 430)
        standardButtons: Dialog.NoButton
        property string operationStatus: ""
        property bool rotationInProgress: false
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }
        onOpened: {
            currentVaultPassphraseField.clear()
            newVaultPassphraseField.clear()
            confirmVaultPassphraseField.clear()
            operationStatus = ""
            rotationInProgress = false
        }
        onClosed: {
            currentVaultPassphraseField.clear()
            newVaultPassphraseField.clear()
            confirmVaultPassphraseField.clear()
        }
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: qsTr("Enter the current passphrase and confirm a new one. All saved credentials remain in the vault; only the encryption passphrase changes.")
                color: window.muted
                wrapMode: Text.WordWrap
            }
            TextField {
                id: currentVaultPassphraseField
                Layout.fillWidth: true
                placeholderText: qsTr("Current vault passphrase")
                echoMode: TextInput.Password
                selectByMouse: true
            }
            TextField {
                id: newVaultPassphraseField
                Layout.fillWidth: true
                placeholderText: qsTr("New vault passphrase (at least 12 bytes)")
                echoMode: TextInput.Password
                selectByMouse: true
            }
            TextField {
                id: confirmVaultPassphraseField
                Layout.fillWidth: true
                placeholderText: qsTr("Confirm new vault passphrase")
                echoMode: TextInput.Password
                selectByMouse: true
            }
            Label {
                Layout.fillWidth: true
                visible: operationStatus.length > 0
                text: operationStatus
                color: operationStatus.startsWith(qsTr("Vault passphrase changed successfully"))
                    ? "#2f7d55" : window.muted
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Cancel")
                    enabled: !changeVaultPassphraseDialog.rotationInProgress
                    onClicked: changeVaultPassphraseDialog.close()
                }
                Button {
                    text: qsTr("Change passphrase")
                    enabled: !changeVaultPassphraseDialog.rotationInProgress
                        && currentVaultPassphraseField.text.length > 0
                        && newVaultPassphraseField.text.length >= 12
                        && newVaultPassphraseField.text === confirmVaultPassphraseField.text
                        && newVaultPassphraseField.text !== currentVaultPassphraseField.text
                    onClicked: {
                        changeVaultPassphraseDialog.rotationInProgress = true
                        operationStatus = qsTr("Changing the vault passphrase…")
                        chat.changeCredentialVaultPassphrase(
                            currentVaultPassphraseField.text,
                            newVaultPassphraseField.text,
                            confirmVaultPassphraseField.text)
                        currentVaultPassphraseField.clear()
                        newVaultPassphraseField.clear()
                        confirmVaultPassphraseField.clear()
                    }
                }
            }
        }
        Connections {
            target: chat
            function onSecretStorageOperationFinished(operation, jid, success, error) {
                if (operation !== "change-passphrase")
                    return
                changeVaultPassphraseDialog.rotationInProgress = false
                changeVaultPassphraseDialog.operationStatus = success
                    ? qsTr("Vault passphrase changed successfully.")
                    : qsTr("Could not change the vault passphrase: %1").arg(error)
            }
        }
    }

    FolderDialog {
        id: historyBackupFolderDialog
        title: qsTr("Choose a folder for scheduled history backups")
        onAccepted: chat.setScheduledHistoryBackupDirectory(selectedFolder)
    }

    FileDialog {
        id: historyExportDialog
        title: qsTr("Export local message history")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("Asteria JSON Lines (*.jsonl)")]
        defaultSuffix: "jsonl"
        onAccepted: chat.exportHistory(selectedFile)
    }

    FileDialog {
        id: historyImportDialog
        title: qsTr("Import local message history")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Asteria JSON Lines (*.jsonl)")]
        onAccepted: historyImportConfirmation.open()
    }

    Dialog {
        id: historyImportConfirmation
        title: qsTr("Merge local history?")
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 440)
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: chat.importHistory(historyImportDialog.selectedFile)
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            Label {
                Layout.fillWidth: true
                text: qsTr("The selected export will be merged into the currently signed-in account. Existing messages are kept and duplicates are skipped. Invalid exports are rejected without partial changes. Pending outgoing messages are restored as failed and will not be sent automatically.")
                color: window.ink
                wrapMode: Text.WordWrap
            }
        }
    }

    Dialog {
        id: subscriptionRequestsDialog
        title: qsTr("Presence subscription requests")
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 480)
        height: Math.min(window.height - 48, 520)
        standardButtons: Dialog.NoButton
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            spacing: 10
            Label {
                Layout.fillWidth: true
                text: qsTr("People asking to receive your presence. Accepting grants them access to your availability; it does not automatically subscribe you to theirs.")
                color: window.muted; wrapMode: Text.WordWrap
            }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 8
                model: chat.subscriptionRequests
                delegate: Rectangle {
                    required property string jid
                    required property string statusText
                    required property string oldJid
                    width: ListView.view.width
                    height: requestColumn.implicitHeight + 20
                    radius: 12
                    color: window.surface
                    ColumnLayout {
                        id: requestColumn
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 5
                        Label { text: jid; color: window.ink; font.bold: true; Layout.fillWidth: true; elide: Text.ElideRight }
                        Label {
                            visible: statusText.length > 0
                            text: statusText
                            color: window.muted; wrapMode: Text.WordWrap; Layout.fillWidth: true
                        }
                        Label {
                            visible: oldJid.length > 0
                            text: qsTr("Account moved from %1").arg(oldJid)
                            color: window.muted; wrapMode: Text.WordWrap; Layout.fillWidth: true
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Item { Layout.fillWidth: true }
                            Button { text: qsTr("Refuse"); onClicked: chat.refuseSubscriptionRequest(jid) }
                            Button { text: qsTr("Accept"); onClicked: chat.acceptSubscriptionRequest(jid) }
                        }
                    }
                }
                Label {
                    anchors.centerIn: parent
                    visible: chat.subscriptionRequests.length === 0
                    text: qsTr("No pending presence requests.")
                    color: window.muted
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button { text: qsTr("Close"); onClicked: subscriptionRequestsDialog.close() }
            }
        }
    }

    Dialog {
        id: roomManagementDialog
        title: qsTr("Group chat management")
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 520)
        height: Math.min(window.height - 48, 650)
        standardButtons: Dialog.NoButton
        onOpened: {
            chat.refreshRoomState()
            roomSubjectField.text = chat.roomSubject
            roomNicknameField.text = chat.roomNickname
        }
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: chat.selectedPeer
                color: window.muted
                elide: Text.ElideMiddle
            }
            Label { text: qsTr("Invite someone"); color: window.ink; font.bold: true }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: roomInviteJidField
                    Layout.fillWidth: true
                    placeholderText: "person@example.org"
                    selectByMouse: true
                    inputMethodHints: Qt.ImhEmailCharactersOnly
                }
                Button {
                    text: qsTr("Invite")
                    enabled: chat.connected && roomInviteJidField.text.trim().length > 2
                    onClicked: {
                        chat.inviteRoomParticipant(roomInviteJidField.text, roomInviteReasonField.text)
                        roomInviteJidField.clear()
                        roomInviteReasonField.clear()
                    }
                }
            }
            TextField {
                id: roomInviteReasonField
                Layout.fillWidth: true
                placeholderText: qsTr("Optional invitation message")
                selectByMouse: true
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
            Label { text: qsTr("Room subject"); color: window.ink; font.bold: true }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: roomSubjectField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Room subject")
                    selectByMouse: true
                }
                Button {
                    text: qsTr("Save")
                    enabled: chat.connected && chat.canChangeRoomSubject
                    onClicked: chat.setRoomSubject(roomSubjectField.text)
                }
            }
            Label { text: qsTr("Your nickname"); color: window.ink; font.bold: true }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: roomNicknameField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Nickname")
                    selectByMouse: true
                }
                Button {
                    text: qsTr("Change")
                    enabled: chat.connected && roomNicknameField.text.trim().length > 0
                    onClicked: chat.setRoomNickname(roomNicknameField.text)
                }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Participants"); color: window.ink; font.bold: true }
                Item { Layout.fillWidth: true }
                Label { text: chat.roomParticipants.length; color: window.muted }
            }
            ListView {
                id: roomParticipantList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 4
                model: chat.roomParticipants
                delegate: RowLayout {
                    required property string nickname
                    required property string jid
                    required property string role
                    required property string affiliation
                    width: ListView.view.width
                    spacing: 8
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: nickname
                            color: window.ink
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: (jid.length ? jid + " · " : "") + role + " · " + affiliation
                            color: window.muted
                            font.pixelSize: 10
                            elide: Text.ElideRight
                        }
                    }
                    ToolButton {
                        visible: chat.canSetRoomRoles && nickname !== chat.roomNickname
                        text: "−"
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Remove participant")
                        onClicked: {
                            window.pendingKickNickname = nickname
                            kickConfirmDialog.open()
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button { text: qsTr("Close"); onClicked: roomManagementDialog.close() }
            }
        }
    }

    Dialog {
        id: kickConfirmDialog
        title: qsTr("Remove participant?")
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 390)
        standardButtons: Dialog.NoButton
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }
        ColumnLayout {
            width: parent.width
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: qsTr("Remove %1 from this room? They may be able to join again unless the room has a separate ban.").arg(window.pendingKickNickname)
                color: window.muted
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button { text: qsTr("Cancel"); onClicked: kickConfirmDialog.close() }
                Button {
                    text: qsTr("Remove")
                    onClicked: {
                        chat.kickRoomParticipant(window.pendingKickNickname)
                        kickConfirmDialog.close()
                    }
                }
            }
        }
    }

    Dialog {
        id: roomInvitationDialog
        title: qsTr("Group chat invitation")
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 430)
        standardButtons: Dialog.NoButton
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }
        onOpened: invitationNicknameField.forceActiveFocus()
        ColumnLayout {
            width: parent.width
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: qsTr("%1 invited you to %2").arg(chat.roomInvitations.length
                    ? chat.roomInvitations[0].inviter : "").arg(window.activeInvitationRoom)
                color: window.ink
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: chat.roomInvitations.length > 0 && chat.roomInvitations[0].reason.length > 0
                text: chat.roomInvitations.length ? chat.roomInvitations[0].reason : ""
                color: window.muted
                wrapMode: Text.WordWrap
            }
            TextField {
                id: invitationNicknameField
                Layout.fillWidth: true
                placeholderText: qsTr("Nickname to use in this room")
                selectByMouse: true
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Decline")
                    onClicked: chat.declineRoomInvitation(window.activeInvitationRoom)
                }
                Button {
                    text: qsTr("Accept invitation")
                    enabled: invitationNicknameField.text.trim().length > 0
                    onClicked: chat.acceptRoomInvitation(window.activeInvitationRoom, invitationNicknameField.text)
                }
            }
        }
    }

    Dialog {
        id: downloadConfirmDialog
        title: qsTr("Download this file?")
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 430)
        standardButtons: Dialog.NoButton
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }
        ColumnLayout {
            width: parent.width
            spacing: 14
            Label {
                Layout.fillWidth: true
                text: qsTr("Only save files from people you trust. Downloads are limited to 256 MiB, use HTTPS and are saved without being opened automatically.")
                color: window.muted
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                text: window.pendingDownloadUrl.toString()
                color: window.ink
                elide: Text.ElideMiddle
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button { text: qsTr("Cancel"); onClicked: downloadConfirmDialog.close() }
                Button {
                    id: downloadSaveButton
                    text: qsTr("Choose save location")
                    onClicked: {
                        downloadConfirmDialog.close()
                        downloadSaveDialog.open()
                    }
                    background: Rectangle { radius: 10; color: window.accent }
                    contentItem: Label { text: downloadSaveButton.text; color: "white"; horizontalAlignment: Text.AlignHCenter }
                }
            }
        }
    }

    FileDialog {
        id: downloadSaveDialog
        title: qsTr("Save downloaded file")
        fileMode: FileDialog.SaveFile
        onAccepted: chat.downloadFile(window.pendingDownloadUrl, selectedFile)
    }

    FileDialog {
        id: attachmentDialog
        title: qsTr("Choose a file to upload")
        fileMode: FileDialog.OpenFile
        onAccepted: {
            window.pendingUploadFile = selectedFile
            uploadConfirmDialog.open()
        }
    }

    Dialog {
        id: uploadConfirmDialog
        title: qsTr("Upload this file?")
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 430)
        standardButtons: Dialog.NoButton
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }
        ColumnLayout {
            width: parent.width
            spacing: 14
            Label {
                Layout.fillWidth: true
                text: qsTr("A copy of this file will be uploaded to the XMPP server's HTTP upload service. The server and anyone with the resulting link may be able to access it. This upload is not end-to-end encrypted.")
                color: window.muted
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                text: window.pendingUploadFile.toString().split("/").pop()
                color: window.ink
                elide: Text.ElideMiddle
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button { text: qsTr("Cancel"); onClicked: uploadConfirmDialog.close() }
                Button {
                    id: uploadFileButton
                    text: qsTr("Upload")
                    onClicked: {
                        uploadConfirmDialog.close()
                        chat.uploadFile(window.pendingUploadFile)
                    }
                    background: Rectangle { radius: 10; color: window.accent }
                    contentItem: Label { text: uploadFileButton.text; color: "white"; horizontalAlignment: Text.AlignHCenter }
                }
            }
        }
    }

    Dialog {
        id: roomDialog
        title: qsTr("Join a group chat")
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 430)
        standardButtons: Dialog.NoButton
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }
        onOpened: roomJidField.forceActiveFocus()
        ColumnLayout {
            width: parent.width
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: qsTr("Enter the room address and the nickname to use in that room.")
                color: window.muted
                wrapMode: Text.WordWrap
            }
            TextField {
                id: roomJidField
                Layout.fillWidth: true
                placeholderText: "room@conference.example.org"
                selectByMouse: true
            }
            TextField {
                id: joinRoomNicknameField
                Layout.fillWidth: true
                placeholderText: qsTr("Nickname")
                selectByMouse: true
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Browse group chat services and rooms…")
                enabled: chat.connected
                onClicked: {
                    chat.refreshMucServices()
                    roomDirectoryDialog.open()
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button { text: qsTr("Cancel"); onClicked: roomDialog.close() }
                Button {
                    id: joinRoomButton
                    text: qsTr("Join")
                    enabled: chat.connected && roomJidField.text.trim().length > 2
                             && joinRoomNicknameField.text.trim().length > 0
                    onClicked: {
                        chat.joinRoom(roomJidField.text, joinRoomNicknameField.text)
                        roomDialog.close()
                    }
                    background: Rectangle { radius: 10; color: parent.enabled ? window.accent : window.disabledSurface }
                    contentItem: Label { text: joinRoomButton.text; color: "white"; horizontalAlignment: Text.AlignHCenter }
                }
            }
        }
    }

    Dialog {
        id: roomDirectoryDialog
        title: qsTr("Discover group chat rooms")
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 500)
        height: Math.min(window.height - 48, 600)
        standardButtons: Dialog.NoButton
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            spacing: 10
            Label {
                Layout.fillWidth: true
                text: qsTr("Select a MUC service to query its public room directory. Servers may hide rooms or refuse directory requests.")
                color: window.muted
                wrapMode: Text.WordWrap
            }
            Label { text: qsTr("Group chat services"); color: window.ink; font.bold: true }
            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: 110
                clip: true
                model: chat.mucServices
                delegate: RowLayout {
                    required property string modelData
                    width: ListView.view.width
                    Label { Layout.fillWidth: true; text: modelData; color: window.ink; elide: Text.ElideRight }
                    Button {
                        text: qsTr("Browse")
                        onClicked: chat.discoverRooms(modelData)
                    }
                }
                footer: Label {
                    visible: chat.mucServices.length === 0
                    text: qsTr("No MUC service has been advertised yet.")
                    color: window.muted
                }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: window.border }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Public rooms"); color: window.ink; font.bold: true }
                Item { Layout.fillWidth: true }
                Label { text: chat.discoveredRooms.length; color: window.muted }
            }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: chat.discoveredRooms
                delegate: ItemDelegate {
                    required property string jid
                    required property string name
                    width: ListView.view.width
                    text: name + "  ·  " + jid
                    onClicked: {
                        roomJidField.text = jid
                        roomDirectoryDialog.close()
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button { text: qsTr("Close"); onClicked: roomDirectoryDialog.close() }
            }
        }
    }

    Dialog {
        id: omemoDevicesDialog
        title: qsTr("OMEMO devices for %1").arg(chat.selectedPeer)
        modal: true
        standardButtons: Dialog.Close
        width: Math.min(window.width - 40, 620)
        onOpened: chat.checkOwnOmemoPublication()

        contentItem: ColumnLayout {
            spacing: 10

            Frame {
                Layout.fillWidth: true
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 6
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Your device's server-side OMEMO publication")
                        color: window.ink
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        text: chat.ownOmemoPublicationStatus
                        color: window.muted
                        wrapMode: Text.WordWrap
                    }
                    BusyIndicator {
                        Layout.alignment: Qt.AlignHCenter
                        running: chat.ownOmemoPublicationLoading
                        visible: running
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Button {
                            text: qsTr("Check own publication")
                            enabled: chat.connected && chat.omemoReady
                                && !chat.ownOmemoPublicationLoading
                            onClicked: chat.checkOwnOmemoPublication()
                        }
                        Button {
                            text: qsTr("Repair own device list")
                            visible: chat.ownOmemoDeviceListRepairAvailable
                            enabled: chat.connected && chat.omemoReady
                                && !chat.ownOmemoPublicationLoading
                            onClicked: chat.repairOwnOmemoDeviceList()
                        }
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                text: chat.omemoDevicesStatus
                color: window.muted
                wrapMode: Text.WordWrap
            }
            BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                running: chat.omemoDevicesLoading || chat.omemoTrustDecisionLoading
                visible: running
            }
            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: chat.omemoDevices.length > 0 ? 280 : 0
                visible: chat.omemoDevices.length > 0
                clip: true
                model: chat.omemoDevices
                spacing: 8

                delegate: Frame {
                    required property var modelData
                    width: ListView.view.width

                    ColumnLayout {
                        anchors.fill: parent
                        Label {
                            Layout.fillWidth: true
                            text: modelData.label + " · " + modelData.trustLevel
                            color: window.ink
                            wrapMode: Text.WordWrap
                        }
                        TextEdit {
                            Layout.fillWidth: true
                            Layout.preferredHeight: contentHeight
                            text: qsTr("OMEMO fingerprint: %1").arg(modelData.fingerprint)
                            color: window.muted
                            font.family: "monospace"
                            font.pixelSize: 10
                            wrapMode: TextEdit.WrapAnywhere
                            textFormat: TextEdit.PlainText
                            readOnly: true
                            selectByMouse: true
                            selectByKeyboard: true
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Button {
                                text: qsTr("Authenticate")
                                enabled: chat.connected && chat.omemoReady
                                         && !chat.omemoTrustDecisionLoading
                                         && modelData.trustLevelCode !== "Authenticated"
                                onClicked: {
                                    window.pendingOmemoDevicePeer = chat.selectedPeer
                                    window.pendingOmemoDeviceKeyId = modelData.keyId
                                    window.pendingOmemoDeviceFingerprint = modelData.fingerprint
                                    window.pendingOmemoTrustAction = "authenticate"
                                    omemoTrustDecisionDialog.open()
                                }
                            }
                            Button {
                                text: qsTr("Distrust")
                                enabled: chat.connected && chat.omemoReady
                                         && !chat.omemoTrustDecisionLoading
                                         && modelData.trustLevelCode !== "Manually distrusted"
                                onClicked: {
                                    window.pendingOmemoDevicePeer = chat.selectedPeer
                                    window.pendingOmemoDeviceKeyId = modelData.keyId
                                    window.pendingOmemoDeviceFingerprint = modelData.fingerprint
                                    window.pendingOmemoTrustAction = "distrust"
                                    omemoTrustDecisionDialog.open()
                                }
                            }
                        }
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("This list shows devices currently known to this client. A trust level is local key-management metadata, not proof that the person or device has been independently verified.")
                color: window.muted
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Automatic or manual trust is not the same as authenticated identity. Do not treat a device as authenticated unless its key has been verified through an appropriate independent process.")
                color: window.muted
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Refresh device list")
                    enabled: chat.connected && chat.omemoReady && !chat.omemoDevicesLoading
                    onClicked: chat.refreshOmemoDevices()
                }
            }
        }
    }

    Dialog {
        id: omemoTrustDecisionDialog
        title: qsTr("OMEMO identity key decision")
        modal: true
        standardButtons: Dialog.NoButton
        width: Math.min(window.width - 40, 560)
        onOpened: independentVerificationCheck.checked = false

        contentItem: ColumnLayout {
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: window.pendingOmemoTrustAction === "authenticate"
                    ? qsTr("Only authenticate this device after independently verifying that the complete public IdentityKey below matches the contact's key through a separate authenticated channel.")
                    : qsTr("This marks the selected identity key as manually distrusted. QXmpp will exclude it from future OMEMO encryption decisions according to its trust policy.")
                color: window.ink
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Contact: %1").arg(window.pendingOmemoDevicePeer)
                color: window.muted
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("OMEMO fingerprint (IdentityKey, lowercase hex in eight groups):")
                color: window.muted
            }
            TextEdit {
                Layout.fillWidth: true
                Layout.preferredHeight: contentHeight
                text: window.pendingOmemoDeviceFingerprint
                color: window.ink
                font.family: "monospace"
                font.pixelSize: 10
                wrapMode: TextEdit.WrapAnywhere
                textFormat: TextEdit.PlainText
                readOnly: true
                selectByMouse: true
                selectByKeyboard: true
            }
            CheckBox {
                id: independentVerificationCheck
                Layout.fillWidth: true
                visible: window.pendingOmemoTrustAction === "authenticate"
                text: qsTr("The complete key matches.")
            }
            Label {
                Layout.fillWidth: true
                visible: window.pendingOmemoTrustAction === "authenticate"
                text: qsTr("Compare every character with the contact through an independent authenticated channel. Do not rely on the device label or an automatic trust level.")
                color: window.muted
                wrapMode: Text.WordWrap
                font.pixelSize: 11
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("This is the exact 32-byte public IdentityKey, shown as lowercase hexadecimal in eight groups of eight characters. It is not a locally invented hash.")
                color: window.muted
                wrapMode: Text.WordWrap
                font.pixelSize: 11
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Cancel")
                    onClicked: omemoTrustDecisionDialog.close()
                }
                Button {
                    text: window.pendingOmemoTrustAction === "authenticate"
                        ? qsTr("Confirm authentication")
                        : qsTr("Confirm distrust")
                    enabled: !chat.omemoTrustDecisionLoading
                             && window.pendingOmemoDevicePeer.length > 0
                             && window.pendingOmemoDeviceKeyId.length > 0
                             && (window.pendingOmemoTrustAction !== "authenticate"
                                 || independentVerificationCheck.checked)
                    onClicked: {
                        chat.makeOmemoDeviceTrustDecision(
                            window.pendingOmemoDevicePeer,
                            window.pendingOmemoDeviceKeyId,
                            window.pendingOmemoTrustAction === "authenticate",
                            true)
                        omemoTrustDecisionDialog.close()
                    }
                }
            }
        }
    }

    Dialog {
        id: loginDialog
        title: qsTr("Connect an XMPP account")
        modal: true
        focus: true
        closePolicy: chat.connected ? Popup.CloseOnEscape | Popup.CloseOnPressOutside : Popup.NoAutoClose
        anchors.centerIn: Overlay.overlay
        width: Math.min(window.width - 36, 430)
        standardButtons: Dialog.NoButton
        background: Rectangle { color: window.panel; radius: 18; border.color: window.border }
        onOpened: {
            if (jidField.text.length === 0)
                jidField.text = chat.lastAccountJid
            passwordField.clear()
            vaultPassphraseField.clear()
            vaultPassphraseConfirmationField.clear()
            if (chat.credentialProvider === "system-keyring" && chat.rememberAccountPassword
                && jidField.text.trim().length > 0)
                chat.requestRememberedPassword(jidField.text)
            jidField.forceActiveFocus()
        }
        onClosed: {
            chat.invalidateRememberedPasswordLookup()
            passwordField.clear()
            vaultPassphraseField.clear()
            vaultPassphraseConfirmationField.clear()
        }
        ColumnLayout {
            width: parent.width
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: chat.credentialProvider === "system-keyring"
                    ? qsTr("Sign in with your XMPP address. Saving the password in the Secret Service provider is optional.")
                    : chat.credentialProvider === "passphrase-vault"
                        ? qsTr("Sign in with your XMPP address. You may optionally save the password in your encrypted vault.")
                        : qsTr("Sign in with your XMPP address. Account passwords will not be saved.")
                color: window.muted; wrapMode: Text.WordWrap
            }
            Item {
                Layout.fillWidth: true
                implicitHeight: jidField.implicitHeight
                TextField {
                    id: jidField
                    anchors.fill: parent
                    placeholderText: "you@example.org"
                    selectByMouse: true
                    inputMethodHints: Qt.ImhEmailCharactersOnly
                    onTextEdited: {
                        // A lookup for the previous address must not populate this account.
                        chat.invalidateRememberedPasswordLookup()
                        passwordField.clear()
                    }
                    onEditingFinished: {
                        if (chat.credentialProvider === "system-keyring" && chat.rememberAccountPassword
                            && passwordField.text.length === 0 && text.trim().length > 0)
                            chat.requestRememberedPassword(text)
                    }
                }
                DropArea {
                    anchors.fill: parent
                    keys: ["text/plain"]
                    onDropped: function(drop) {
                        if (!drop.hasText || drop.text.trim().length === 0)
                            return
                        chat.invalidateRememberedPasswordLookup()
                        passwordField.clear()
                        jidField.text = drop.text.trim()
                        jidField.forceActiveFocus()
                        jidField.cursorPosition = jidField.text.length
                        drop.acceptProposedAction()
                    }
                }
            }
            Item {
                Layout.fillWidth: true
                implicitHeight: passwordField.implicitHeight
                TextField {
                    id: passwordField
                    anchors.fill: parent
                    placeholderText: qsTr("Password")
                    echoMode: TextInput.Password
                    selectByMouse: true
                    onAccepted: signInButton.clicked()
                }
                DropArea {
                    anchors.fill: parent
                    keys: ["text/plain"]
                    onDropped: function(drop) {
                        if (!drop.hasText)
                            return
                        passwordField.text = drop.text
                        passwordField.forceActiveFocus()
                        passwordField.cursorPosition = passwordField.text.length
                        drop.acceptProposedAction()
                    }
                }
            }
            TextField {
                id: vaultPassphraseField
                Layout.fillWidth: true
                visible: chat.credentialProvider === "passphrase-vault"
                placeholderText: qsTr("Vault passphrase (at least 12 bytes)")
                echoMode: TextInput.Password
                selectByMouse: true
            }
            TextField {
                id: vaultPassphraseConfirmationField
                Layout.fillWidth: true
                visible: chat.credentialProvider === "passphrase-vault"
                    && !chat.credentialVaultExists && rememberPasswordCheck.checked && rememberPasswordCheck.checked
                placeholderText: qsTr("Confirm new vault passphrase")
                echoMode: TextInput.Password
                selectByMouse: true
            }
            Button {
                Layout.fillWidth: true
                visible: chat.credentialProvider === "passphrase-vault" && chat.credentialVaultExists
                text: qsTr("Load saved password")
                enabled: jidField.text.trim().length > 0 && vaultPassphraseField.text.length >= 12
                onClicked: {
                    chat.requestRememberedPassword(jidField.text, vaultPassphraseField.text)
                    vaultPassphraseField.clear()
                }
            }
            Label {
                Layout.fillWidth: true
                visible: chat.credentialProvider === "passphrase-vault"
                text: chat.credentialVaultExists
                    ? qsTr("The existing encrypted vault is unlocked only for this operation. Asteria does not save its passphrase.")
                    : qsTr("A new encrypted vault is created after a successful sign-in when password saving is enabled. Choose a passphrase of at least 12 bytes and confirm it.")
                color: window.muted; wrapMode: Text.WordWrap; font.pixelSize: 10
            }
            RowLayout {
                Layout.fillWidth: true
                visible: chat.credentialProvider !== "disabled"
                CheckBox {
                    id: rememberPasswordCheck
                    Layout.fillWidth: true
                    text: chat.credentialProvider === "system-keyring"
                        ? qsTr("Remember password in system keyring")
                        : qsTr("Remember password in encrypted vault")
                    checked: chat.rememberAccountPassword
                    onToggled: {
                        chat.setRememberAccountPassword(checked)
                        if (checked && chat.credentialProvider === "system-keyring"
                            && passwordField.text.length === 0 && jidField.text.trim().length > 0)
                            chat.requestRememberedPassword(jidField.text)
                    }
                }
                ToolButton {
                    text: qsTr("Forget")
                    enabled: jidField.text.trim().length > 0
                        && (chat.credentialProvider === "system-keyring"
                            || (chat.credentialProvider === "passphrase-vault"
                                && vaultPassphraseField.text.length >= 12))
                    onClicked: {
                        chat.forgetRememberedPassword(jidField.text, vaultPassphraseField.text)
                        vaultPassphraseField.clear()
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Remove this account's saved password from the selected provider")
                }
            }
            Label {
                Layout.fillWidth: true
                visible: !chat.connected && !chat.connecting && chat.status !== "Not connected"
                text: chat.status
                color: window.dangerText; wrapMode: Text.WordWrap; font.pixelSize: 11
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button { text: qsTr("Cancel"); enabled: chat.connected; onClicked: loginDialog.close() }
                Button {
                    id: signInButton
                    text: chat.connecting ? qsTr("Connecting…") : qsTr("Connect")
                    enabled: !chat.connecting && jidField.text.trim().length > 0
                        && passwordField.text.length > 0
                        && (!rememberPasswordCheck.checked
                            || chat.credentialProvider !== "passphrase-vault"
                            || (vaultPassphraseField.text.length >= 12
                                && (chat.credentialVaultExists
                                    || vaultPassphraseField.text === vaultPassphraseConfirmationField.text)))
                    onClicked: {
                        chat.connectAccount(jidField.text, passwordField.text,
                                            vaultPassphraseField.text,
                                            vaultPassphraseConfirmationField.text)
                        passwordField.clear()
                        vaultPassphraseField.clear()
                        vaultPassphraseConfirmationField.clear()
                    }
                    background: Rectangle { radius: 10; color: parent.enabled ? window.accent : window.disabledSurface }
                    contentItem: Label { text: signInButton.text; color: "white"; horizontalAlignment: Text.AlignHCenter }
                }
            }
        }
        Connections {
            target: chat
            function onConnectedChanged() {
                if (chat.connected) loginDialog.close()
            }
            function onRememberedPasswordRetrieved(jid, password, found, error) {
                if (!loginDialog.opened || jidField.text.trim().split("/")[0] !== jid)
                    return
                if (found && passwordField.text.length === 0)
                    passwordField.text = password
                vaultPassphraseField.clear()
            }
            function onSecretStorageOperationFinished(operation, jid, success, error) {
                if (operation === "forget" && success
                    && jidField.text.trim().split("/")[0] === jid)
                    passwordField.clear()
            }
        }
    }

    Connections {
        target: chat
        function onOwnPresenceChanged() {
            ownPresenceTextField.text = chat.ownPresenceText
            ownPresencePicker.currentIndex = Math.max(0, ownPresencePicker.indexOfValue(chat.ownPresenceStatus))
        }
        function onSubscriptionRequestsChanged() {
            if (subscriptionRequestsDialog.opened && chat.subscriptionRequests.length === 0)
                subscriptionRequestsDialog.close()
        }
    }

    Connections {
        target: chat
        function onRoomInvitationsChanged() {
            if (chat.roomInvitations.length === 0) {
                roomInvitationDialog.close()
                window.activeInvitationRoom = ""
            } else if (!roomInvitationDialog.opened) {
                window.activeInvitationRoom = chat.roomInvitations[0].roomJid
                invitationNicknameField.text = ""
                roomInvitationDialog.open()
            } else if (!chat.roomInvitations.some(invitation => invitation.roomJid === window.activeInvitationRoom)) {
                window.activeInvitationRoom = chat.roomInvitations[0].roomJid
                invitationNicknameField.text = ""
            }
        }
    }

    Component.onCompleted: {
        if (chat.credentialProviderChoiceRequired)
            firstRunCredentialProviderDialog.open()
        else if (!chat.connected)
            loginDialog.open()
    }
}
