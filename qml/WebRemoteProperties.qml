/**
 *  OSM
 *  Copyright (C) 2026

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
import QtQuick 2.13
import QtQuick.Controls 2.13
import QtQuick.Controls.Material 2.13
import QtQuick.Layouts 1.12

/**
 * Web remote settings: on/off, the address to open on the iPad, the PIN.
 */
Item {
    RowLayout {
        anchors.fill: parent
        spacing: 16

        ColumnLayout {
            Layout.alignment: Qt.AlignTop
            spacing: 2

            Switch {
                text: qsTr("Web remote")
                checked: webRemote.enabled
                onToggled: webRemote.enabled = checked
                font.bold: true
            }
            RowLayout {
                spacing: 6
                Label {
                    text: qsTr("port")
                    color: Material.secondaryTextColor
                }
                SpinBox {
                    from: 1024
                    to: 65535
                    editable: true
                    value: webRemote.port
                    onValueModified: webRemote.port = value
                    textFromValue: function(v) { return String(v); }
                    valueFromText: function(t) { return Number(t); }
                    implicitWidth: 140
                }
            }
        }

        ColumnLayout {
            Layout.alignment: Qt.AlignTop
            spacing: 2
            Label {
                text: qsTr("PIN")
                color: Material.secondaryTextColor
            }
            RowLayout {
                Label {
                    text: webRemote.pin
                    font.pixelSize: 30
                    font.bold: true
                    font.letterSpacing: 4
                }
                Button {
                    text: qsTr("New PIN")
                    flat: true
                    onClicked: webRemote.newPin()
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("make a new PIN: anyone connected has to enter it again")
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            spacing: 2
            Label {
                text: webRemote.enabled ? qsTr("On the iPad, open Safari and go to:") : qsTr("Turn it on, then open the address it shows in Safari on the iPad (same Wi-Fi).")
                color: Material.secondaryTextColor
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Repeater {
                model: webRemote.addresses
                TextEdit {
                    // selectable, so it can be copied
                    text: modelData
                    readOnly: true
                    selectByMouse: true
                    font.pixelSize: 20
                    font.bold: index === 0
                    color: Material.foreground
                }
            }
            Label {
                visible: webRemote.error.length > 0
                text: webRemote.error
                color: Material.color(Material.Red)
            }
            Label {
                visible: webRemote.listening
                text: webRemote.clients === 1 ? qsTr("1 device connected") :
                                                qsTr("%1 devices connected").arg(webRemote.clients)
                color: webRemote.clients > 0 ? Material.color(Material.Green) : Material.secondaryTextColor
            }
        }
    }
}
