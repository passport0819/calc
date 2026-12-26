import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A date shown as text; clicking it opens a month calendar to pick another.
// Its title opens a page of years, so a far year is a few clicks away.
// A QDate from datecalc arrives here as a JS Date at UTC midnight, so the
// model's dates are read with the getUTC*() functions: the local getters
// would give the day before in every time zone west of UTC. A picked day goes
// back as noon of that day in local time (day()), which Qt turns into that
// same calendar day. Not midnight: where summer time starts at midnight that
// day has none, and the day before would come out (0.17.0).
// By keyboard (the field is a tab stop): closed, ↑ and ↓ step a day and Space
// or Enter opens the calendar; open, the arrows, PageUp/PageDown (Shift: a
// year), Home and End move in it and Space or Enter picks.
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
        popup.built = true
        popup.year = date.getUTCFullYear()
        popup.month = date.getUTCMonth()
        popup.yearView = false
        cursor = date
        popup.toggle()
    }
    // Closes when the keyboard leaves for somewhere else; not when it goes
    // into the open calendar (0.15.0), which hands its keys back here.
    onActiveFocusChanged: if (!activeFocus) Qt.callLater(() => { if (!field.activeFocus && !popup.keysHere) popup.close() })
    // Where the keyboard is: the field or its open calendar.
    readonly property bool keyboardHere: activeFocus || popup.keysHere

    // The day (or, in the year view, the year) the arrows have reached in
    // the calendar, at UTC midnight like the model's dates. Marked only
    // while the field has the keyboard.
    property var cursor: date

    // The day, months and days away from a date; a day the month does not
    // have becomes its last one, and it stays within the allowed range.
    function moved(from, months, days) {
        const total = from.getUTCFullYear() * 12 + from.getUTCMonth() + months
        const last = new Date(Date.UTC(Math.floor(total / 12), total % 12 + 1, 0)).getUTCDate()
        const day = months === 0 ? from.getUTCDate() : Math.min(from.getUTCDate(), last)
        const time = Date.UTC(Math.floor(total / 12), total % 12, day + days)
        return new Date(Math.max(minimumDate.getTime(), Math.min(maximumDate.getTime(), time)))
    }
    function day(y, m, d) {
        return new Date(y, m, d, 12)
    }
    function localDay(a) {
        return day(a.getUTCFullYear(), a.getUTCMonth(), a.getUTCDate())
    }
    function pick(a) {
        picked(localDay(a))
    }
    function moveCursor(months, days) {
        cursor = moved(cursor, months, days)
        popup.showMonth(modelMonth(cursor))
        popup.showPage(cursor.getUTCFullYear() - cursor.getUTCFullYear() % 20)
    }

    // The mouse has gone to a month (counted from year 0): the day the keys
    // act on goes there too, so they pick and move in what is shown.
    function goToMonth(total) {
        cursor = moved(cursor, total - modelMonth(cursor), 0)
        popup.showMonth(modelMonth(cursor))
    }
    // Or to another page of years; the month shown stays until a year is
    // chosen.
    function goToPage(start) {
        cursor = moved(cursor, (start - popup.pageStart) * 12, 0)
        popup.showPage(start)
    }

    // True when the key was for the calendar, or for the closed field.
    function handleKey(event) {
        const key = event.key
        const step = {}
        step[Qt.Key_Left] = [-1, 0]
        step[Qt.Key_Right] = [1, 0]
        step[Qt.Key_Up] = [0, -1]
        step[Qt.Key_Down] = [0, 1]
        const move = step[key]
        // 0.15.0: the open calendar has the keyboard; Tab and Shift+Tab
        // close it and go on from the field, as they did when it had none.
        if (popup.visible && popup.keysHere && (key === Qt.Key_Tab || key === Qt.Key_Backtab)) {
            popup.close()
            field.nextItemInFocusChain(key === Qt.Key_Tab).forceActiveFocus(Qt.TabFocusReason)
            return true
        }
        if (!popup.visible) {
            if (key !== Qt.Key_Up && key !== Qt.Key_Down)
                return false
            pick(moved(date, 0, -move[1]))
            return true
        }
        const inYears = popup.yearView
        if (move) {
            const n = move[0] + move[1] * (inYears ? popup.yearColumns : 7)
            moveCursor(inYears ? 12 * n : 0, inYears ? 0 : n)
        } else if (key === Qt.Key_PageUp || key === Qt.Key_PageDown) {
            moveCursor((key === Qt.Key_PageUp ? -1 : 1) * (inYears ? 240 : event.modifiers & Qt.ShiftModifier ? 12 : 1), 0)
        } else if (!inYears && (key === Qt.Key_Home || key === Qt.Key_End)) {
            const last = new Date(Date.UTC(cursor.getUTCFullYear(), cursor.getUTCMonth() + 1, 0)).getUTCDate()
            moveCursor(0, (key === Qt.Key_Home ? 1 : last) - cursor.getUTCDate())
        } else if (key === Qt.Key_Return || key === Qt.Key_Enter || key === Qt.Key_Space) {
            if (event.isAutoRepeat)
                return true
            if (inYears) {
                popup.showMonth(modelMonth(cursor))
                popup.yearView = false
            } else {
                pick(cursor)
                popup.close()
            }
        } else {
            return false
        }
        return true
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
        // 0.15.0: a screen reader hears the calendar open and then the day
        // (or year) the arrows reach; the keys go to the field, which moves
        // in the calendar as before.
        name: qsTr("Calendar")
        keyTarget: field
        keysName: qsTr("Calendar, %1").arg(yearView ? field.cursor.getUTCFullYear()
                                                    : english.toString(field.localDay(field.cursor), "dddd, MMMM d, yyyy"))
        readonly property var english: Qt.locale("en_US")

        // The calendar (some 70 keys) is made when it is first opened, not
        // with the page (0.17.0); from then on it stays.
        property bool built: false
        // The month shown (month: 0 to 11).
        property int year: 2000
        property int month: 0
        readonly property int shownMonth: year * 12 + month

        // The year view shows the page of 20 years starting at pageStart.
        property bool yearView: false
        property int pageStart: 0
        readonly property int yearColumns: 4
        readonly property int firstPage: field.minimumDate.getUTCFullYear() - field.minimumDate.getUTCFullYear() % 20
        readonly property int lastPage: field.maximumDate.getUTCFullYear() - field.maximumDate.getUTCFullYear() % 20

        // Shows a month, counted from year 0; a step past the allowed range
        // stops at its first or last month instead of doing nothing.
        function showMonth(total) {
            const clamped = Math.max(field.modelMonth(field.minimumDate),
                                     Math.min(field.modelMonth(field.maximumDate), total))
            year = Math.floor(clamped / 12)
            month = clamped % 12
        }
        function showPage(start) {
            pageStart = Math.max(firstPage, Math.min(lastPage, start))
        }

        contentItem: Loader {
            active: popup.built
            sourceComponent: calendarView
        }
    }

    Component {
        id: calendarView
        Column {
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
                                            : popup.shownMonth > field.modelMonth(field.minimumDate)
                    Accessible.name: popup.yearView ? qsTr("Previous hundred years") : qsTr("Previous year")
                    onClicked: popup.yearView ? field.goToPage(popup.pageStart - 100)
                                              : field.goToMonth(popup.shownMonth - 12)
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
                                            : popup.shownMonth > field.modelMonth(field.minimumDate)
                    Accessible.name: popup.yearView ? qsTr("Previous years") : qsTr("Previous month")
                    onClicked: popup.yearView ? field.goToPage(popup.pageStart - 20)
                                              : field.goToMonth(popup.shownMonth - 1)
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
                                         : popup.english.standaloneMonthName(popup.month) + " " + popup.year
                    Accessible.name: popup.yearView ? qsTr("Back to the month") : qsTr("Choose a year")
                    onClicked: {
                        if (popup.yearView) {
                            field.goToMonth(popup.shownMonth)
                            popup.yearView = false
                        } else {
                            popup.showPage(popup.year - popup.year % 20)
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
                                            : popup.shownMonth < field.modelMonth(field.maximumDate)
                    Accessible.name: popup.yearView ? qsTr("Next years") : qsTr("Next month")
                    onClicked: popup.yearView ? field.goToPage(popup.pageStart + 20)
                                              : field.goToMonth(popup.shownMonth + 1)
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
                                            : popup.shownMonth < field.modelMonth(field.maximumDate)
                    Accessible.name: popup.yearView ? qsTr("Next hundred years") : qsTr("Next year")
                    onClicked: popup.yearView ? field.goToPage(popup.pageStart + 100)
                                              : field.goToMonth(popup.shownMonth + 12)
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
                        year: popup.year
                        month: popup.month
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
                            ring: field.keyboardHere && field.sameDay(field.cursor, year, month, day)
                            opacity: !enabled ? 0.35 : month === popup.month ? 1 : 0.55
                            enabled: field.inRange(year, month, day)
                            Accessible.name: popup.english.toString(field.day(year, month, day), "dddd, MMMM d, yyyy")
                            // 0.15.0: the day the field shows, for a screen reader.
                            Accessible.selected: selected
                            background: Rectangle {
                                radius: Math.min(4, theme.radius)
                                color: dayKey.selected ? theme.accent
                                     : dayKey.hovered ? Qt.rgba(theme.controlColor.r, theme.controlColor.g, theme.controlColor.b, theme.hoverFillAlpha)
                                     : "transparent"
                                border.width: dayKey.ring ? Math.max(2, theme.borderWidth)
                                            : dayKey.today && !dayKey.selected ? theme.borderWidth : 0
                                border.color: theme.accent
                                // On the selected day, which is filled with
                                // the accent, an inner line shows the frame.
                                Rectangle {
                                    visible: dayKey.ring && dayKey.selected
                                    anchors.fill: parent
                                    anchors.margins: 2
                                    radius: parent.radius
                                    color: "transparent"
                                    border.width: 1
                                    border.color: theme.accentForeground
                                }
                            }
                            onClicked: {
                                field.picked(field.day(year, month, day))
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
                    columns: popup.yearColumns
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
                            active: year === popup.year
                            ring: field.keyboardHere && year === field.cursor.getUTCFullYear()
                            Accessible.selected: year === popup.year
                            enabled: year >= field.minimumDate.getUTCFullYear() && year <= field.maximumDate.getUTCFullYear()
                            onClicked: {
                                field.goToMonth(year * 12 + popup.month)
                                popup.yearView = false
                            }
                        }
                    }
                }
            }
        }
    }
}
