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
import QtQuick 2.12
import QtQuick.Controls 2.12
import QtQuick.Layouts 1.12
import QtQuick.Controls.Material 2.12
import "../elements"

/**
 * Settings of a Clock chart. dataObject is the ClockView.
 */
Item {
    id: panel
    property var dataObject
    readonly property var colors: ["#FFFFFF", "#8BC34A", "#00E676", "#FFC107", "#FF9800", "#F44336", "#29B6F6", "#E040FB"]

    ColumnLayout {
        anchors.fill: parent
        spacing: 6

        RowLayout {
            spacing: 8

            TitledCombo {
                title: qsTr("format")
                Layout.preferredWidth: 160
                model: [qsTr("24 hour"), qsTr("12 hour")]
                currentIndex: dataObject && dataObject.hours24 ? 0 : 1
                onActivated: function(index) {
                    dataObject.set24h(index === 0);
                }
            }

            CheckBox {
                text: qsTr("show date")
                checked: dataObject ? dataObject.showDate : false
                onClicked: dataObject.setShowDate(checked)
            }

            Label {
                text: qsTr("colour")
                leftPadding: 12
            }

            Repeater {
                model: panel.colors
                Rectangle {
                    width: 30
                    height: 30
                    radius: 4
                    color: modelData
                    border.width: dataObject && Qt.colorEqual(dataObject.textColor, modelData) ? 3 : 1
                    border.color: dataObject && Qt.colorEqual(dataObject.textColor, modelData) ?
                                      Material.accent : (applicationAppearance.darkMode ? "#555" : "#999")
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: dataObject.setColor(modelData)
                    }
                }
            }

            Item {
                Layout.fillWidth: true
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font.pixelSize: 12
            color: Material.secondaryTextColor
            text: qsTr("The clock fills its chart: pop it out (↗) to put it on another screen.")
        }

        Item {
            Layout.fillHeight: true
        }
    }
}
