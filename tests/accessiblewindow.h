#pragma once

#include <QAccessible>
#include <QtTest>

#include "uiwindow.h"

// A UiWindow that switches accessibility on the way a screen reader does
// and records what Qt hands to one: the shared part of the UI test classes
// that check names and announcements.
class AccessibleUiWindow : public UiWindow {
protected:
    struct Event {
        QAccessible::Event type;
        QString message;
    };
    static inline QList<Event> s_events;
    static inline QAccessible::UpdateHandler s_previousHandler = nullptr;

    static void updateHandler(QAccessibleEvent *event) {
        Event e{event->type(), QString()};
        if (event->type() == QAccessible::Announcement)
            e.message = static_cast<QAccessibleAnnouncementEvent *>(event)->message();
        s_events << e;
    }
    static QStringList announcements() {
        QStringList out;
        for (const Event &e : std::as_const(s_events))
            if (e.type == QAccessible::Announcement)
                out << e.message;
        return out;
    }
    static QString joined() { return announcements().join(" | "); }

    QString nameOf(QQuickItem *item) const {
        QAccessibleInterface *i = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
        return i ? i->text(QAccessible::Name) : QStringLiteral("<no interface>");
    }
    QString descriptionOf(QQuickItem *item) const {
        QAccessibleInterface *i = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
        return i ? i->text(QAccessible::Description) : QStringLiteral("<no interface>");
    }

    // For initTestCase and cleanupTestCase.
    void openAccessibleWindow(const QString &mode) {
        openWindow(mode);
        if (QTest::currentTestFailed())
            return;
        s_previousHandler = QAccessible::installUpdateHandler(updateHandler);
        QAccessible::setActive(true);
        QVERIFY(QAccessible::isActive());
    }
    void closeAccessibleWindow() {
        closeWindow();
        QAccessible::installUpdateHandler(s_previousHandler);
        QAccessible::setActive(false);
    }

    // For init: Simple mode, cleared, with no history, memory or events.
    void startInClearedSimple() {
        startTest();
        setMode("simple");
        m_calc->press("C");
        m_calc->clearHistory();
        m_calc->memoryAction("MC", -1);
        settle();
        s_events.clear();
    }
};
