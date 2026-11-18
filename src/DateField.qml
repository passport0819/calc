import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A date shown as text; clicking it opens a month calendar to pick another.
// Its title opens a page of years, so a far year is a few clicks away.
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
        popup.yearView = false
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

        // The year view shows the page of 20 years starting at pageStart.
        property bool yearView: false
        property int pageStart: 0
        readonly property int firstPage: field.minimumDate.getUTCFullYear() - field.minimumDate.getUTCFullYear() % 20
        readonly property int lastPage: field.maximumDate.getUTCFullYear() - field.maximumDate.getUTCFullYear() % 20

        // Shows a month, counted from year 0; a step past the allowed range
        // stops at its first or last month instead of doing nothing.
        function showMonth(total) {
            const clamped = Math.max(field.modelMonth(field.minimumDate),
                                     Math.min(field.modelMonth(field.maximumDate), total))
            calendar.year = Math.floor(clamped / 12)
            calendar.month = clamped % 12
        }
        function showPage(start) {
            pageStart = Math.max(firstPage, Math.min(lastPage, start))
        }

        contentItem: Column {
            spacing: 4

            Item {
                width: parent.width
                height: Math.round(theme.fontSize * 2.4)

                // Day view: « and » step a year, ‹ and › a month. Year view:
                // ‹ and › step a page of 20 years, « and » a hundred years.
                // Without the year steps, 1990 was about 440 clicks away.
                CalcKey {
                    id: previousYear
                    objectName: "calendar_previous_year"
                    command: "previousyear"
                    text: "«"
                    kind: "flat"
                    width: height
                    height: parent.height
                    enabled: popup.yearView ? popup.pageStart > popup.firstPage
                                            : calendar.year * 12 + calendar.month > field.modelMonth(field.minimumDate)
                    Accessible.name: popup.yearView ? qsTr("Previous hundred years") : qsTr("Previous year")
                    onClicked: popup.yearView ? popup.showPage(popup.pageStart - 100)
                                              : popup.showMonth(calendar.year * 12 + calendar.month - 12)
                }
                CalcKey {
                    id: previous
                    objectName: "calendar_previous"
                    command: "previousmonth"
                    text: "‹"
                    kind: "flat"
                    anchors.left: previousYear.right
                    width: height
                    height: parent.height
                    enabled: popup.yearView ? popup.pageStart > popup.firstPage
                                            : calendar.year * 12 + calendar.month > field.modelMonth(field.minimumDate)
                    Accessible.name: popup.yearView ? qsTr("Previous years") : qsTr("Previous month")
                    onClicked: popup.yearView ? popup.showPage(popup.pageStart - 20)
                                              : popup.showMonth(calendar.year * 12 + calendar.month - 1)
                }
                // The title switches between the month and a page of years
                // to pick from, like the header of the Windows date picker.
                CalcKey {
                    id: title
                    objectName: "calendar_title"
                    command: "calendartitle"
                    anchors.left: previous.right
                    anchors.right: next.left
                    height: parent.height
                    kind: "flat"
                    textScale: 1.1
                    text: popup.yearView ? popup.pageStart + " – " + (popup.pageStart + 19)
                                         : popup.english.standaloneMonthName(calendar.month) + " " + calendar.year
                    Accessible.name: popup.yearView ? qsTr("Back to the month") : qsTr("Choose a year")
                    onClicked: {
                        if (popup.yearView) {
                            popup.yearView = false
                        } else {
                            popup.showPage(calendar.year - calendar.year % 20)
                            popup.yearView = true
                        }
                    }
                }
                CalcKey {
                    id: next
                    objectName: "calendar_next"
                    command: "nextmonth"
                    text: "›"
                    kind: "flat"
                    anchors.right: nextYear.left
                    width: height
                    height: parent.height
                    enabled: popup.yearView ? popup.pageStart < popup.lastPage
                                            : calendar.year * 12 + calendar.month < field.modelMonth(field.maximumDate)
                    Accessible.name: popup.yearView ? qsTr("Next years") : qsTr("Next month")
                    onClicked: popup.yearView ? popup.showPage(popup.pageStart + 20)
                                              : popup.showMonth(calendar.year * 12 + calendar.month + 1)
                }
                CalcKey {
                    id: nextYear
                    objectName: "calendar_next_year"
                    command: "nextyear"
                    text: "»"
                    kind: "flat"
                    anchors.right: parent.right
                    width: height
                    height: parent.height
                    enabled: popup.yearView ? popup.pageStart < popup.lastPage
                                            : calendar.year * 12 + calendar.month < field.modelMonth(field.maximumDate)
                    Accessible.name: popup.yearView ? qsTr("Next hundred years") : qsTr("Next year")
                    onClicked: popup.yearView ? popup.showPage(popup.pageStart + 100)
                                              : popup.showMonth(calendar.year * 12 + calendar.month + 12)
                }
            }

            // Both views take the same room, so the flyout keeps its size.
            Item {
                width: parent.width
                height: weekdays.implicitHeight + days.spacing + calendar.height

                Column {
                    id: days
                    width: parent.width
                    spacing: 4
                    visible: !popup.yearView

                    DayOfWeekRow {
                        id: weekdays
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

                // The year view: 20 years, 4 by 5, in place of the days.
                Grid {
                    id: years
                    anchors.fill: parent
                    visible: popup.yearView
                    columns: 4
                    spacing: 2

                    Repeater {
                        model: 20
                        delegate: CalcKey {
                            required property int index
                            readonly property int year: popup.pageStart + index
                            objectName: "year_" + year
                            command: "year"
                            text: year
                            kind: "flat"
                            textScale: 1.0
                            width: (years.width - years.spacing * (years.columns - 1)) / years.columns
                            height: (years.height - years.spacing * 4) / 5
                            active: year === calendar.year
                            enabled: year >= field.minimumDate.getUTCFullYear() && year <= field.maximumDate.getUTCFullYear()
                            onClicked: {
                                popup.showMonth(year * 12 + calendar.month)
                                popup.yearView = false
                            }
                        }
                    }
                }
            }
        }
    }
}
