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
import "../"

/**
 * A big clock: hours, minutes and seconds, sized to fill the chart.
 * Settings (chart group): clock/color, clock/24h, clock/date.
 */
Item {
    id: view

    property var settings
    property color textColor: settings ? settings.value("clock/color", "#FFFFFF") : "#FFFFFF"
    property bool hours24: settings ? settings.value("clock/24h", "true") === "true" || settings.value("clock/24h", true) === true : true
    property bool showDate: settings ? settings.value("clock/date", "false") === "true" || settings.value("clock/date", false) === true : false

    //! used by ClockProperties.qml
    function setColor(c) {
        if (settings) settings.setValue("clock/color", String(c));
        textColor = c;
    }
    function set24h(on) {
        if (settings) settings.setValue("clock/24h", on);
        hours24 = on;
    }
    function setShowDate(on) {
        if (settings) settings.setValue("clock/date", on);
        showDate = on;
    }

    property date now: new Date()
    Timer {
        // tick just after each second so the seconds never look late
        id: ticker
        running: view.visible
        repeat: false
        interval: 1000 - (new Date()).getMilliseconds() + 5
        onTriggered: {
            view.now = new Date();
            interval = 1000 - view.now.getMilliseconds() + 5;
            restart();
        }
        Component.onCompleted: start()
    }

    function pad(n) {
        return n < 10 ? "0" + n : "" + n;
    }
    readonly property int hour: now.getHours()
    readonly property string timeText: {
        var h = hours24 ? pad(hour) : String(((hour + 11) % 12) + 1);
        return h + ":" + pad(now.getMinutes()) + ":" + pad(now.getSeconds());
    }
    readonly property string suffix: hours24 ? "" : (hour < 12 ? "AM" : "PM")

    Rectangle {
        anchors.fill: parent
        color: applicationAppearance.darkMode ? "black" : applicationWindow.backgroundColor
    }

    PropertiesOpener {
        id: opener
        pushObject: view
        hoverEnabled: true
        propertiesQml: "qrc:/Clock/ClockProperties.qml"
        onClicked: applicationWindow.properiesbar.follow(view, propertiesQml, qsTr("Clock"))
    }
    readonly property bool hovered: opener.containsMouse
    function openSettings() {
        applicationWindow.properiesbar.open(view, opener.propertiesQml, qsTr("Clock"));
    }

    //! leave room for the date line and the AM/PM mark
    readonly property real margin: Math.max(8, Math.min(width, height) * 0.05)

    Item {
        id: face
        anchors.fill: parent
        anchors.margins: view.margin
        anchors.bottomMargin: view.margin + (view.showDate ? dateLabel.height : 0)

        Row {
            anchors.centerIn: parent
            spacing: suffixLabel.visible ? time.height * 0.06 : 0

            Text {
                id: time
                // fixed-width digits so it doesn't jump around as they change
                text: view.timeText
                color: view.textColor
                font.family: "Roboto" // its digits are all the same width
                font.bold: true
                fontSizeMode: Text.Fit
                minimumPixelSize: 10
                font.pixelSize: 1000
                width: face.width * (suffixLabel.visible ? 0.84 : 1)
                height: face.height
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                renderType: Text.QtRendering
            }
            Text {
                id: suffixLabel
                visible: view.suffix.length > 0
                text: view.suffix
                color: view.textColor
                font.family: "Roboto"
                font.bold: true
                font.pixelSize: Math.max(10, time.contentHeight * 0.3)
                anchors.baseline: time.baseline
                renderType: Text.QtRendering
            }
        }
    }

    Text {
        id: dateLabel
        visible: view.showDate
        anchors.bottom: parent.bottom
        anchors.bottomMargin: view.margin
        anchors.horizontalCenter: parent.horizontalCenter
        text: Qt.formatDate(view.now, "dddd d MMMM yyyy")
        color: view.textColor
        opacity: 0.75
        font.pixelSize: Math.max(12, Math.min(view.height * 0.08, view.width * 0.05))
    }
}
