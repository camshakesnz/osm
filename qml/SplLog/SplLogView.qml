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
import QtQuick.Layouts 1.12
import QtQuick.Controls 2.12
import QtQuick.Controls.Material 2.12
import QtQuick.Dialogs 1.3 as D
import OpenSoundMeter 1.0
import SourceModel 1.0
import "../elements"
import "../"

/**
 * SPL log: start/stop, the figures (max peak, max Leq over 5/10/15 min...) and
 * the level over time. The logging itself is splLogger, which keeps going
 * whichever view is showing. Report title and notes: chart group splLog/title, splLog/notes.
 */
Item {
    id: view

    property var settings
    readonly property var logger: splLogger
    property string reportTitle: settings ? settings.value("splLog/title", "") : ""
    property string reportNotes: settings ? settings.value("splLog/notes", "") : ""

    //! used by SplLogProperties.qml
    function setReportTitle(t) {
        if (settings) settings.setValue("splLog/title", t);
        reportTitle = t;
    }
    function setReportNotes(t) {
        if (settings) settings.setValue("splLog/notes", t);
        reportNotes = t;
    }

    readonly property color textColor: applicationAppearance.darkMode ? "#EEEEEE" : "#202020"
    readonly property color dimColor: applicationAppearance.darkMode ? "#9E9E9E" : "#616161"
    readonly property color tileColor: applicationAppearance.darkMode ? "#18181b" : "#F5F5F5"
    readonly property color overColor: "#F44336"

    function fmt(v) {
        return (v === undefined || v === null || isNaN(v)) ? "—" : Number(v).toFixed(1);
    }
    function duration(seconds) {
        var s = Math.floor(seconds);
        var h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60;
        s = s % 60;
        return h + ":" + (m < 10 ? "0" : "") + m + ":" + (s < 10 ? "0" : "") + s;
    }
    function over(v, minutes) {
        return logger.limit > 0 && minutes === logger.limitWindow && !isNaN(v) && v > logger.limit;
    }

    // the figures change once a second: one tick to refresh the bindings
    property int revision: 0
    Connections {
        target: splLogger
        function onUpdated() {
            view.revision++;
        }
    }
    Timer {
        // the clock keeps moving even with no new data
        interval: 1000
        running: view.visible && logger.running
        repeat: true
        onTriggered: view.revision++
    }

    Rectangle {
        anchors.fill: parent
        color: applicationAppearance.darkMode ? "black" : applicationWindow.backgroundColor
    }

    PropertiesOpener {
        id: opener
        pushObject: view
        hoverEnabled: true
        propertiesQml: "qrc:/SplLog/SplLogProperties.qml"
        onClicked: applicationWindow.properiesbar.follow(view, propertiesQml, qsTr("SPL Log"))
    }
    readonly property bool hovered: opener.containsMouse
    function openSettings() {
        applicationWindow.properiesbar.open(view, opener.propertiesQml, qsTr("SPL Log"));
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        anchors.bottomMargin: 26    // the chart's gear sits bottom left
        spacing: 6

        // ------------------------------------------------ start a log: what to measure
        RowLayout {
            Layout.fillWidth: true
            Layout.rightMargin: 150    // the chart type selector sits top right
            spacing: 4

            TitledCombo {
                id: sourceCombo
                displayText: currentText
                tooltip: qsTr("the measurement to log; its SPL meters' calibration (gain) applies")
                Layout.preferredWidth: 190
                Layout.minimumWidth: 120
                enabled: !logger.running
                model: SourceModel {
                    unrollGroups: true
                    list: sourceList
                }
                textRole: "title"
                valueRole: "source"
                currentIndex: {
                    var i = model.indexOf(logger.source);
                    return i >= 0 ? i : 0;
                }
                onActivated: function(index) {
                    logger.source = model.get(index);
                }
            }
            TitledCombo {
                displayText: currentText + qsTr("-weighted")
                tooltip: qsTr("frequency weighting of the level and the Leq")
                Layout.preferredWidth: 140
                enabled: !logger.running
                model: logger.availableCurves()
                currentIndex: model.indexOf(logger.curve)
                onActivated: function(index) {
                    logger.curve = model[index];
                }
            }
            TitledCombo {
                displayText: currentText
                tooltip: qsTr("time weighting of the level and its max")
                Layout.preferredWidth: 96
                enabled: !logger.running
                model: logger.availableTimes()
                currentIndex: model.indexOf(logger.time)
                onActivated: function(index) {
                    logger.time = model[index];
                }
            }
            TitledCombo {
                displayText: qsTr("peak ") + currentText
                tooltip: qsTr("weighting of the peak level")
                Layout.preferredWidth: 104
                enabled: !logger.running
                model: ["C", "Z", "A"]
                currentIndex: model.indexOf(logger.peakCurve)
                onActivated: function(index) {
                    logger.peakCurve = model[index];
                }
            }

            Button {
                id: startButton
                text: logger.running ? "■  " + qsTr("Stop log") : "●  " + qsTr("Start log")
                font.bold: true
                Material.background: logger.running ? Material.color(Material.Red) : Material.color(Material.Green, Material.Shade700)
                Material.foreground: "white"
                onClicked: {
                    if (logger.running) {
                        logger.stop();
                    } else if (logger.hasData) {
                        confirmNew.open();
                    } else {
                        logger.start();
                    }
                }
                ToolTip.visible: hovered
                ToolTip.text: logger.running ? qsTr("stop logging (the figures and graph stay until the next log)")
                                             : qsTr("start a new log: clears the last one")
            }
            Button {
                text: qsTr("Save PDF…")
                enabled: logger.hasData
                onClicked: pdfDialog.open()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("report: the figures and the graph")
            }
            Button {
                text: qsTr("CSV…")
                enabled: logger.hasData
                onClicked: csvDialog.open()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("the data, one line per second")
            }
            Item {
                Layout.fillWidth: true
            }
        }

        // ------------------------------------------------ status line
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Rectangle {
                width: 10
                height: 10
                radius: 5
                color: logger.running ? overColor : dimColor
                SequentialAnimation on opacity {
                    running: logger.running
                    loops: Animation.Infinite
                    NumberAnimation { to: 0.25; duration: 600 }
                    NumberAnimation { to: 1; duration: 600 }
                    onStopped: parent.opacity = 1
                }
            }
            Label {
                color: dimColor
                font.pixelSize: 12
                text: {
                    view.revision;
                    if (logger.running) {
                        return qsTr("Logging %1 since %2 — %3").arg(logger.sourceName)
                                .arg(Qt.formatTime(logger.started, "HH:mm:ss")).arg(view.duration(logger.elapsed));
                    }
                    if (logger.hasData) {
                        return qsTr("Last log: %1, %2 – %3 (%4)").arg(logger.sourceName)
                                .arg(Qt.formatTime(logger.started, "HH:mm:ss"))
                                .arg(Qt.formatTime(logger.stopped, "HH:mm:ss")).arg(view.duration(logger.elapsed));
                    }
                    return qsTr("Not logging. Pick the measurement and weighting, then Start log.");
                }
            }
            Item {
                Layout.fillWidth: true
            }
            Label {
                visible: logger.limit > 0
                color: dimColor
                font.pixelSize: 12
                text: qsTr("limit %1 dB L%2eq %3 min").arg(logger.limit).arg(logger.curve).arg(logger.limitWindow)
            }
        }

        // ------------------------------------------------ the figures
        RowLayout {
            id: tiles
            Layout.fillWidth: true
            Layout.fillHeight: false
            Layout.preferredHeight: Math.max(64, Math.min(130, view.height * 0.22))
            Layout.maximumHeight: Layout.preferredHeight
            spacing: 6

            Tile {
                name: logger.weightingLabel() + " " + qsTr("now")
                value: (view.revision, view.fmt(logger.level))
            }
            Tile {
                name: "L" + logger.peakCurve + "peak " + qsTr("max")
                value: (view.revision, view.fmt(logger.maxPeak))
            }
            Tile {
                name: logger.weightingLabel() + " " + qsTr("max")
                value: (view.revision, view.fmt(logger.maxLevel))
            }
            Repeater {
                model: [5, 10, 15]
                Tile {
                    property real maxValue: (view.revision, logger.leqMax(modelData))
                    name: qsTr("L%1eq %2 min max").arg(logger.curve).arg(modelData)
                    value: view.fmt(maxValue)
                    detail: (view.revision, logger.hasData ?
                                 (logger.partial(modelData) ? qsTr("so far") + " · " : "") +
                                 qsTr("now %1").arg(view.fmt(logger.leqNow(modelData))) : "")
                    alarm: view.over(maxValue, modelData)
                }
            }
            Tile {
                name: qsTr("L%1eq whole log").arg(logger.curve)
                value: (view.revision, view.fmt(logger.leqTotal))
            }
        }

        // ------------------------------------------------ level over time
        SplLogGraph {
            Layout.fillWidth: true
            Layout.fillHeight: true
            logger: splLogger
            dark: applicationAppearance.darkMode
        }
    }

    component Tile: Rectangle {
        property string name
        property string value
        property string detail: ""
        property bool alarm: false
        Layout.fillWidth: true
        Layout.fillHeight: true
        radius: 4
        color: alarm ? Qt.rgba(0.96, 0.26, 0.21, 0.18) : view.tileColor
        border.color: alarm ? view.overColor : (applicationAppearance.darkMode ? "#2c2c30" : "#DDDDDD")

        Label {
            id: tileName
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 4
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            font.pixelSize: Math.max(10, Math.min(13, parent.height * 0.13))
            color: view.dimColor
            text: parent.name
        }
        Label {
            anchors.top: tileName.bottom
            anchors.bottom: tileDetail.top
            anchors.left: parent.left
            anchors.right: parent.right
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            fontSizeMode: Text.Fit
            minimumPixelSize: 10
            font.pixelSize: Math.max(12, parent.height * 0.42)
            font.bold: true
            color: parent.alarm ? view.overColor : view.textColor
            text: parent.value
        }
        Label {
            id: tileDetail
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 3
            height: parent.detail.length ? implicitHeight : 0
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            font.pixelSize: Math.max(9, Math.min(12, parent.height * 0.11))
            color: view.dimColor
            text: parent.detail
        }
    }

    Dialog {
        id: confirmNew
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Start a new log?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        Label {
            text: qsTr("The last log is cleared. Save it as a PDF or CSV first if you need it.")
        }
        onAccepted: logger.start()
    }

    D.FileDialog {
        id: pdfDialog
        selectExisting: false
        title: qsTr("Save the SPL log report")
        folder: (typeof shortcuts !== 'undefined' ? (shortcuts.documents || shortcuts.home) : "")
        defaultSuffix: "pdf"
        nameFilters: ["PDF (*.pdf)"]
        onAccepted: {
            if (!logger.savePdf(pdfDialog.fileUrl, view.reportTitle, view.reportNotes)) {
                message.showError(qsTr("could not save the PDF"));
            }
        }
    }
    D.FileDialog {
        id: csvDialog
        selectExisting: false
        title: qsTr("Save the SPL log data")
        folder: (typeof shortcuts !== 'undefined' ? (shortcuts.documents || shortcuts.home) : "")
        defaultSuffix: "csv"
        nameFilters: ["CSV (*.csv)"]
        onAccepted: {
            if (!logger.saveCsv(csvDialog.fileUrl)) {
                message.showError(qsTr("could not save the CSV"));
            }
        }
    }
}
