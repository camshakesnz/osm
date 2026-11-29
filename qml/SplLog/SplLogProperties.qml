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
 * Settings of an SPL Log chart: the limit, and the report's title and notes.
 * dataObject is the SplLogView; the logging settings are on splLogger.
 */
Item {
    id: panel
    property var dataObject

    ColumnLayout {
        anchors.fill: parent
        spacing: 4

        RowLayout {
            spacing: 6

            TitledCombo {
                title: qsTr("limit")
                tooltip: qsTr("the level not to go over: that Leq tile and the PDF turn red above it")
                Layout.preferredWidth: 130
                readonly property var values: [0, 85, 90, 92, 95, 96, 98, 100, 102, 103, 105, 107, 110]
                model: values.map(function(v) {
                    return v ? v + " dB" : qsTr("off");
                })
                currentIndex: Math.max(0, values.indexOf(splLogger.limit))
                onActivated: function(index) {
                    splLogger.limit = values[index];
                }
            }
            TitledCombo {
                title: qsTr("over")
                tooltip: qsTr("the Leq the limit applies to (the thick line on the graph)")
                Layout.preferredWidth: 120
                readonly property var values: [1, 5, 10, 15]
                model: values.map(function(v) {
                    return v + " min";
                })
                currentIndex: Math.max(0, values.indexOf(splLogger.limitWindow))
                onActivated: function(index) {
                    splLogger.limitWindow = values[index];
                }
            }
            TextField {
                Layout.preferredWidth: 260
                placeholderText: qsTr("report title, e.g. the event and venue")
                text: dataObject ? dataObject.reportTitle : ""
                selectByMouse: true
                onEditingFinished: dataObject.setReportTitle(text)
            }
            TextField {
                Layout.fillWidth: true
                Layout.minimumWidth: 200
                placeholderText: qsTr("notes for the report, e.g. where the mic was")
                text: dataObject ? dataObject.reportNotes : ""
                selectByMouse: true
                onEditingFinished: dataObject.setReportNotes(text)
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font.pixelSize: 12
            color: Material.secondaryTextColor
            text: qsTr("Levels are what the SPL meters show: calibrate the measurement first. A copy of every log is saved as it runs to %1").arg(splLogger.csvPath ? splLogger.csvPath.replace(/\/[^\/]*$/, "") : qsTr("the app data folder"))
        }

        Item {
            Layout.fillHeight: true
        }
    }
}
