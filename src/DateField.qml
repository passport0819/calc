import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A date shown as text; clicking it opens a month calendar to pick another.
// A QDate from datecalc arrives here as a JS Date at UTC midnight, so the
// model's dates are read with the getUTC*() functions: the local getters
// would give the day before in every time zone west of UTC. A picked day goes
// back as new Date(y, m, d) in local time, which Qt turns into that same
// calendar day.
CalcKey {
    id: field

    property date date: datecalc.today()
    property date minimumDate: datecalc.minimumDate
    property date maximumDate: datecalc.maximumDate
    signal picked(date date)

    kind: "op"
    textScale: 1.1
    textAlignment: Text.AlignLeft
    leftPadding: 10
    text: datecalc.formatDate(date) + "  ▾"
    onClicked: {
        calendar.year = date.getUTCFullYear()
        calendar.month = date.getUTCMonth()
        popup.toggle()
    }

    function close() {
        const wasOpen = popup.visible
        popup.close()
        return wasOpen
    }

    // A calendar day as one comparable number, yyyymmdd with a 0-based month.
    function dayKey(y, m, d) {
        return (y * 100 + m) * 100 + d
    }
    function modelDay(a) {
        return dayKey(a.getUTCFullYear(), a.getUTCMonth(), a.getUTCDate())
    }
    // The month of a model date, counted from year 0, to compare months.
    function modelMonth(a) {
        return a.getUTCFullYear() * 12 + a.getUTCMonth()
    }

    function sameDay(a, y, m, d) {
        return modelDay(a) === dayKey(y, m, d)
    }

    function inRange(y, m, d) {
        const day = dayKey(y, m, d)
        return day >= modelDay(minimumDate) && day <= modelDay(maximumDate)
    }

    Flyout {
        id: popup
        anchorItem: field
        preferredWidth: theme.fontSize * 24
        readonly property var english: Qt.locale("en_US")

        contentItem: Column {
            spacing: 4

            Item {
                width: parent.width
                height: Math.round(theme.fontSize * 2.4)

                CalcKey {
                    id: previous
                    objectName: "calendar_previous"
                    command: "previousmonth"
                    text: "‹"
                    kind: "flat"
                    width: height
                    height: parent.height
                    enabled: calendar.year * 12 + calendar.month > field.modelMonth(field.minimumDate)
                    Accessible.name: qsTr("Previous month")
                    onClicked: {
                        if (calendar.month === 0) {
                            calendar.month = 11
                            calendar.year -= 1
                        } else {
                            calendar.month -= 1
                        }
                    }
                }
                Label {
                    anchors.left: previous.right
                    anchors.right: next.left
                    height: parent.height
                    text: popup.english.standaloneMonthName(calendar.month) + " " + calendar.year
                    color: theme.foreground
                    font.pixelSize: Math.round(theme.fontSize * 1.1)
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }
                CalcKey {
                    id: next
                    objectName: "calendar_next"
                    command: "nextmonth"
                    text: "›"
                    kind: "flat"
                    anchors.right: parent.right
                    width: height
                    height: parent.height
                    enabled: calendar.year * 12 + calendar.month < field.modelMonth(field.maximumDate)
                    Accessible.name: qsTr("Next month")
                    onClicked: {
                        if (calendar.month === 11) {
                            calendar.month = 0
                            calendar.year += 1
                        } else {
                            calendar.month += 1
                        }
                    }
                }
            }

            DayOfWeekRow {
                width: parent.width
                locale: popup.english
                delegate: Label {
                    required property string shortName
                    text: shortName.slice(0, 2)
                    color: theme.muted
                    font.pixelSize: Math.round(theme.fontSize * 0.95)
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }

            MonthGrid {
                id: calendar
                width: parent.width
                height: Math.round(theme.fontSize * 15)
                locale: popup.english
                spacing: 2

                delegate: CalcKey {
                    id: dayKey
                    required property int day
                    required property int month
                    required property int year
                    required property bool today
                    readonly property bool selected: field.sameDay(field.date, year, month, day)
                    objectName: "day_" + year + "_" + (month + 1) + "_" + day
                    command: "day"
                    text: day
                    kind: "flat"
                    textScale: 1.0
                    active: selected
                    opacity: !enabled ? 0.35 : month === calendar.month ? 1 : 0.55
                    enabled: field.inRange(year, month, day)
                    Accessible.name: popup.english.toString(new Date(year, month, day), "dddd, MMMM d, yyyy")
                    background: Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: dayKey.selected ? theme.accent
                             : dayKey.hovered ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.hoverFillAlpha)
                             : "transparent"
                        border.width: dayKey.today && !dayKey.selected ? theme.borderWidth : 0
                        border.color: theme.accent
                    }
                    onClicked: {
                        field.picked(new Date(year, month, day))
                        popup.close()
                    }
                }
            }
        }
    }
}
