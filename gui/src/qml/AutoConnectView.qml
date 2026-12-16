import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Controls.Material

import org.streetpea.chiaking

Rectangle {
    id: view
    color: "black"
    property bool wakeFailed: false

    function cancel() {
        Chiaki.stopAutoConnect();
        root.showMainView();
    }

    Keys.onEscapePressed: view.cancel()
    Shortcut { sequence: "Ctrl+Q"; onActivated: view.cancel() }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.RightButton
        onClicked: view.cancel()
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(460, parent.width - 32)
        spacing: 16
        BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: !view.wakeFailed && (Chiaki.psnBusy || !Chiaki.psnStatus)
            running: visible
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: view.wakeFailed ? qsTr("The console did not wake in time.")
                : Chiaki.psnStatus || qsTr("Looking for your console…")
        }
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            Button {
                visible: !view.wakeFailed && !Chiaki.psnBusy && !!Chiaki.psnStatus
                text: Chiaki.psnNeedsLogin ? qsTr("Sign in") : qsTr("Retry")
                onClicked: {
                    if (Chiaki.psnNeedsLogin)
                        root.showPSNTokenDialog(false, true);
                    else
                        Chiaki.retryPsn();
                }
            }
            Button {
                text: view.wakeFailed ? qsTr("Show consoles") : qsTr("Cancel")
                onClicked: view.cancel()
            }
        }
    }

    Connections {
        target: Chiaki
        function onWakeupStartFailed() { view.wakeFailed = true; }
    }
}
