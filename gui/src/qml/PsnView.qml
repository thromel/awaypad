import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Controls.Material

import org.streetpea.chiaking

Rectangle {
    id: view
    color: "black"
    property bool cancelling: false

    function stop() {
        if (cancelling)
            return;
        cancelling = true;
        const closing = !!Chiaki.session;
        Chiaki.psnCancel(false);
        if (!closing)
            root.showMainView();
    }

    Keys.onEscapePressed: view.stop()
    Shortcut { sequence: "Ctrl+Q"; onActivated: view.stop() }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.RightButton
        onClicked: view.stop()
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(460, parent.width - 32)
        spacing: 16
        BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: Chiaki.psnBusy
            running: visible
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: Chiaki.psnStatus || qsTr("Connecting through PSN…")
        }
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            Button {
                visible: Chiaki.psnCanReconnect
                text: qsTr("Retry connection")
                onClicked: Chiaki.retryPsn()
            }
            Button {
                enabled: !view.cancelling
                text: Chiaki.psnBusy ? qsTr("Cancel") : qsTr("Show consoles")
                onClicked: view.stop()
            }
        }
    }
    Connections {
        target: Chiaki
        function onSessionChanged() {
            if (!Chiaki.session && !Chiaki.psnBusy)
                root.showMainView();
        }
    }
}
