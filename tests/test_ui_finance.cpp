#include <QtTest>

#include <QClipboard>
#include <QGuiApplication>
#include <QJSValue>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QWheelEvent>

#include "testregistry.h"
#include "uiwindow.h"

// Gate G159: the Finance page in the real QML window, offscreen, driven by
// clicks and key presses the way the user does. A window of its own
// (tests/uiwindow.h), with the session saying calc was closed in Finance, so
// UiTests stays as it is. Every QML warning
// fails the test that caused it.
class FinanceUiTests : public UiWindow {
    Q_OBJECT

    // Puts the keyboard back on the window's key handler.
    void unfocus() {
        QMetaObject::invokeMethod(root(), "restoreKeyFocus");
        if (QQuickItem *handler = find("keyHandler"))
            handler->forceActiveFocus();
        settle();
        QCOMPARE(focusName(), QString("keyHandler"));
    }

    // The page's Flickable; a missing one fails the test (see need()).
    QQuickItem *flick() { return need("financeFlick"); }

    // Every visible control (key_*, field_*) of the page lies inside the
    // window and the page, has room, and no two overlap; no text of the page
    // is cut off. With `scrolls` false the page must fit without scrolling,
    // so every text lies inside the window too.
    void checkGeometry(const QString &label, bool scrolls = false) {
        settle();
        QQuickItem *page = flick();
        QVERIFY2(page, qPrintable(label + ": no finance page"));
        QCOMPARE(page->property("interactive").toBool(), scrolls);
        const QRectF window(0, 0, m_window->width(), m_window->height());
        const QRectF pageRect = page->mapRectToScene(QRectF(0, 0, page->width(), page->height()));
        QList<QQuickItem *> controls;
        QList<QRectF> rects;
        QList<QQuickItem *> inPage;
        collect(page, inPage);
        for (QQuickItem *item : allItems()) {
            const QString name = item->objectName();
            if (!item->isVisible())
                continue;
            const QRectF r = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
            if (name.startsWith("key_") || name.startsWith("field_")) {
                QVERIFY2(r.width() >= 8 && r.height() >= 8, qPrintable(QString("%1: %2 collapsed").arg(label, name)));
                // On a page that scrolls, a key below is reached by scrolling:
                // only its sides must be in the window.
                const bool below = scrolls && inPage.contains(item);
                QVERIFY2(below ? (r.left() >= -0.5 && r.right() <= window.right() + 0.5)
                               : window.adjusted(-0.5, -0.5, 0.5, 0.5).contains(r),
                         qPrintable(QString("%1: %2 outside the window: %3,%4 %5x%6").arg(label, name)
                                        .arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height())));
                if (inPage.contains(item) && !below)
                    QVERIFY2(pageRect.adjusted(-0.5, -0.5, 0.5, 0.5).contains(r),
                             qPrintable(QString("%1: %2 outside the page").arg(label, name)));
                if (QQuickItem *content = item->property("contentItem").value<QQuickItem *>())
                    QVERIFY2(!content->property("truncated").toBool(),
                             qPrintable(QString("%1: text of %2 cut off").arg(label, name)));
                controls << item;
                rects << r;
            }
            // Every text of the page shows whole.
            if (inPage.contains(item) && item->property("truncated").isValid()
                && !item->property("text").toString().isEmpty() && item->property("elide").isValid()) {
                QVERIFY2(!item->property("truncated").toBool(),
                         qPrintable(QString("%1: '%2' cut off").arg(label, item->property("text").toString())));
                QVERIFY2(item->property("paintedWidth").toReal() <= item->width() + 0.5,
                         qPrintable(QString("%1: '%2' wider than its box").arg(label,
                                        item->property("text").toString())));
                QVERIFY2(r.left() >= -0.5 && r.right() <= window.right() + 0.5,
                         qPrintable(QString("%1: '%2' outside the window").arg(label,
                                        item->property("text").toString())));
                if (!scrolls)
                    QVERIFY2(r.bottom() <= window.bottom() + 0.5,
                             qPrintable(QString("%1: '%2' below the window").arg(label,
                                            item->property("text").toString())));
            }
        }
        QVERIFY2(controls.size() >= 4, qPrintable(label + ": too few controls found"));
        for (int i = 0; i < controls.size(); ++i)
            for (int j = i + 1; j < controls.size(); ++j) {
                if (controls[i]->isAncestorOf(controls[j]) || controls[j]->isAncestorOf(controls[i]))
                    continue;
                const QRectF overlap = rects[i].intersected(rects[j]);
                QVERIFY2(overlap.width() < 0.5 || overlap.height() < 0.5,
                         qPrintable(QString("%1: %2 overlaps %3").arg(label, controls[i]->objectName(),
                                                                      controls[j]->objectName())));
            }
    }

    // The shown result rows as "label = value".
    QStringList rows() const {
        QStringList list;
        for (int i = 0; i < 5; ++i) {
            QQuickItem *row = find(QString("financeRow_%1").arg(i));
            if (!row)
                break;
            QList<QQuickItem *> items;
            collect(row, items);
            QString label, value;
            for (QQuickItem *item : items) {
                if (item->objectName() == "financeRowLabel")
                    label = item->property("text").toString();
                if (item->objectName() == "financeRowValue")
                    value = item->property("text").toString();
            }
            list << label + " = " + value;
        }
        return list;
    }

    void fill(int calculation, const QVariantMap &inputs) {
        m_finance->clear();
        m_finance->setCalculation(calculation);
        for (auto it = inputs.begin(); it != inputs.end(); ++it)
            m_finance->setInput(it.key(), it.value().toString());
        settle();
    }

private slots:
    // Calc was last closed in Finance.
    void initTestCase() { openWindow("finance"); }

    void cleanupTestCase() { closeWindow(); }

    void init() { startTest(); }

    void cleanup() { endTest(); }

    // The session said Finance, so calc opened there (G35 for the new mode);
    // switching writes it back. G185: it built the Finance page and no
    // other on the way.
    void opensInSavedFinanceMode() {
        QCOMPARE(m_startMode, QString("finance"));
        QCOMPARE(m_startPage, QString("FinancePage"));
        QCOMPARE(m_startPages, qsizetype(1));
        QCOMPARE(textOf("modeTitle"), QString("Finance"));
        QVERIFY(find("key_fincalc"));
        // 0.11.3: the keyboard starts in the first field, so an amount can
        // be typed at once.
        QTRY_COMPARE(focusName(), QString("field_compound_principal"));
        type("12");
        QCOMPARE(m_finance->inputs().value("compound.principal").toString(), QString("12"));
        m_finance->clear();
        setMode("programmer");
        QCOMPARE(m_session->mode(), QString("programmer"));
        setMode("finance");
        QCOMPARE(m_session->mode(), QString("finance"));
        QVERIFY(m_session->flush());
        QFile file(m_dir.filePath("state/session.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(file.readAll()).object().value("mode").toString(), QString("finance"));
    }

    // From the navigation pane (right after Date calculation) and by Alt+5.
    void switchesByNavigationAndAltFive() {
        setMode("scientific");
        fill(Finance::Loan, {});
        click(find("key_nav"));
        QTRY_VERIFY(find("nav_finance"));
        QQuickItem *date = find("nav_date");
        QQuickItem *financeEntry = find("nav_finance");
        QQuickItem *converterHeading = find("nav_converter_0");
        QVERIFY(date && financeEntry && converterHeading);
        const qreal dateY = date->mapToScene(QPointF()).y();
        const qreal financeY = financeEntry->mapToScene(QPointF()).y();
        QVERIFY(financeY > dateY);
        QVERIFY(financeY - dateY < date->height() * 1.5);
        QVERIFY(converterHeading->mapToScene(QPointF()).y() > financeY);
        QCOMPARE(financeEntry->property("text").toString(), QString("Finance"));
        click(financeEntry);
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(mode(), QString("finance"));
        QCOMPARE(textOf("modeTitle"), QString("Finance"));
        // 0.11.3: the keyboard is in the first field of the calculation
        // shown; what is typed goes there.
        QTRY_COMPARE(focusName(), QString("field_loan_amount"));
        type("1500");
        QCOMPARE(m_finance->inputs().value("loan.amount").toString(), QString("1500"));

        press(Qt::Key_2, Qt::AltModifier);
        QCOMPARE(mode(), QString("scientific"));
        QCOMPARE(focusName(), QString("keyHandler"));
        press(Qt::Key_5, Qt::AltModifier);
        QCOMPARE(mode(), QString("finance"));
        QVERIFY(find("key_fincalc"));
        // What was typed is still there, and the cursor is behind it.
        QTRY_COMPARE(focusName(), QString("field_loan_amount"));
        type("0");
        QCOMPARE(m_finance->inputs().value("loan.amount").toString(), QString("15000"));
        // The help opens from the field (F1), and Escape closes it.
        QObject *help = root()->findChild<QObject *>("help");
        QVERIFY(help);
        press(Qt::Key_F1);
        QTRY_VERIFY(help->property("visible").toBool());
        press(Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!overlayBusy(), OverlayExitMs);
        QCOMPARE(m_finance->inputs().value("loan.amount").toString(), QString("15000"));
        // Alt+5 works from a field too, and from Finance Alt+4 goes on.
        m_finance->setCalculation(Finance::Loan);
        settle();
        click(find("field_loan_amount"));
        QCOMPARE(focusName(), QString("field_loan_amount"));
        press(Qt::Key_4, Qt::AltModifier);
        QCOMPARE(mode(), QString("date"));
        QCOMPARE(focusName(), QString("keyHandler"));
        press(Qt::Key_5, Qt::AltModifier);
        QCOMPARE(mode(), QString("finance"));
        QTRY_COMPARE(focusName(), QString("field_loan_amount"));
        m_finance->clear();
        unfocus();
    }

    // 0.11.3: in a wide window the plan year by year stands to the right of
    // the fields and the result; in a narrow one below them, as before.
    void planBesideTheFieldsWhenWide() {
        setMode("finance");
        unfocus();
        auto rect = [&](const char *name) {
            QQuickItem *item = find(name);
            return item ? item->mapRectToScene(QRectF(0, 0, item->width(), item->height())) : QRectF();
        };
        auto said = [](const QRectF &r) {
            return QString("%1,%2 %3x%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
        };
        resize(760, 640);
        fill(Finance::Loan, {{"loan.amount", "10000"}, {"loan.rate", "12"}, {"loan.years", "2"}});
        QVERIFY(m_finance->ok());
        settle();
        QRectF plan = rect("financePlan");
        QRectF copy = rect("key_financeplancopy");
        QRectF picker = rect("key_fincalc");
        QRectF result = rect("financeResult");
        QRectF assumption = rect("financeAssumption");
        QVERIFY(plan.isValid() && copy.isValid() && picker.isValid() && result.isValid() && assumption.isValid());
        // To the right of the fields, from the top of the page, in the window.
        QVERIFY2(plan.left() >= picker.right() + 8, qPrintable(said(plan) + " / " + said(picker)));
        QVERIFY2(plan.top() < result.top(), qPrintable(said(plan) + " / " + said(result)));
        QVERIFY2(plan.right() <= 760 - 8, qPrintable(said(plan)));
        QVERIFY2(plan.width() >= 240, qPrintable(said(plan)));
        QVERIFY2(copy.left() >= picker.right() + 8 && copy.bottom() <= plan.top(), qPrintable(said(copy)));
        // What the calculation assumes stays at the left, under the result.
        QVERIFY2(assumption.right() <= picker.right() + 0.5 && assumption.top() > result.bottom(),
                 qPrintable(said(assumption)));
        QVERIFY(!flick()->property("interactive").toBool());
        checkGeometry("760x640, loan over 2 years");
        // A plan longer than the window: the page scrolls to its end.
        fill(Finance::Loan, {{"loan.amount", "10000"}, {"loan.rate", "5"}, {"loan.years", "60"}});
        settle();
        QVERIFY(flick()->property("interactive").toBool());
        plan = rect("financePlan");
        const QRectF page = flick()->mapRectToScene(QRectF(0, 0, flick()->width(), flick()->height()));
        QVERIFY2(qAbs(page.top() + flick()->property("contentHeight").toReal() - plan.bottom() - 8) <= 16,
                 qPrintable(QString("content %1, plan %2").arg(flick()->property("contentHeight").toReal()).arg(said(plan))));
        checkGeometry("760x640, loan over 60 years", true);
        // Scrolled to the plan's end, the fields and the result are still
        // where they were: only the plan moves.
        const QRectF pickerAtTop = rect("key_fincalc");
        const QRectF resultAtTop = rect("financeResult");
        flick()->setProperty("contentY", flick()->property("contentHeight").toReal() - flick()->height());
        settle();
        QVERIFY2(rect("financePlan").bottom() <= 640, qPrintable(said(rect("financePlan"))));
        QCOMPARE(rect("key_fincalc"), pickerAtTop);
        QCOMPARE(rect("financeResult"), resultAtTop);
        QCOMPARE(rect("financeAssumption").left(), pickerAtTop.left());
        QVERIFY2(rect("financeAssumption").bottom() <= 640, qPrintable(said(rect("financeAssumption"))));
        // A window too low for the fields and the result scrolls them too.
        resize(760, 300);
        flick()->setProperty("contentY", 100);
        settle();
        QVERIFY2(rect("key_fincalc").top() < pickerAtTop.top() - 50, qPrintable(said(rect("key_fincalc"))));
        resize(760, 640);
        flick()->setProperty("contentY", 0);
        settle();
        QCOMPARE(rect("key_fincalc"), pickerAtTop);
        // No plan (depreciation): nothing at the right, the page fits.
        fill(Finance::Depreciation, {{"depreciation.cost", "12000"}, {"depreciation.residual", "2000"},
                                     {"depreciation.life", "5"}});
        settle();
        QVERIFY(!find("financePlan"));
        checkGeometry("760x640, depreciation");

        // Narrow: the plan below the result and its rows, the assumption last.
        resize(400, 640);
        fill(Finance::Loan, {{"loan.amount", "10000"}, {"loan.rate", "12"}, {"loan.years", "2"}});
        settle();
        plan = rect("financePlan");
        picker = rect("key_fincalc");
        assumption = rect("financeAssumption");
        const QRectF lastRow = rect("financeRow_1");
        QVERIFY(plan.isValid() && lastRow.isValid());
        QVERIFY2(qAbs(plan.left() - picker.left()) <= 0.5, qPrintable(said(plan)));
        QVERIFY2(plan.top() > lastRow.bottom(), qPrintable(said(plan) + " / " + said(lastRow)));
        QVERIFY2(assumption.top() > plan.bottom(), qPrintable(said(assumption) + " / " + said(plan)));
        checkGeometry("400x640, loan over 2 years");
        m_finance->clear();
        unfocus();
    }

    // 0.11.4: scrolled past, the plan's column titles stay at the top of
    // the page, each over its column, beside the fields and below them.
    void planTitlesStayWhenScrolling_data() {
        QTest::addColumn<int>("width");
        QTest::newRow("beside the fields") << 760;
        QTest::newRow("below the result") << 400;
    }
    void planTitlesStayWhenScrolling() {
        QFETCH(int, width);
        setMode("finance");
        unfocus();
        resize(width, 640);
        fill(Finance::Loan, {{"loan.amount", "10000"}, {"loan.rate", "5"}, {"loan.years", "60"}});
        QVERIFY(m_finance->ok());
        settle();
        const auto scene = [](QQuickItem *item) { return item->mapRectToScene(QRectF(0, 0, item->width(), item->height())); };
        const auto named = [this](const QString &name) {
            QList<QQuickItem *> items;
            for (QQuickItem *item : allItems())
                if (item->objectName() == name && item->isVisible())
                    items << item;
            return items;
        };
        const auto said = [](const QRectF &r) {
            return QString("%1,%2 %3x%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
        };
        // At the top the plan shows its own titles and nothing is pinned.
        QVERIFY(!find("financePlanHead"));
        const QList<QQuickItem *> cells = named("financePlanCell");
        QCOMPARE(cells.size(), 62 * 4);
        QStringList titles;
        for (int i = 0; i < 4; ++i)
            titles << cells.at(i)->property("text").toString();
        QCOMPARE(titles.at(0), QString("Year"));

        // Scrolled into the plan: the titles are at the top of the page.
        const QRectF page = scene(flick());
        const qreal last = flick()->property("contentHeight").toReal() - flick()->height();
        // Not yet where the plan's own titles are still in view.
        const qreal planTop = scene(find("financePlan")).top() - page.top();
        QVERIFY2(planTop + 150 < last, qPrintable(QString("%1 of %2").arg(planTop).arg(last)));
        if (planTop > 20) {
            flick()->setProperty("contentY", planTop - 10);
            settle();
            QVERIFY(!find("financePlanHead"));
        }
        flick()->setProperty("contentY", planTop + 150);
        settle();
        QQuickItem *head = find("financePlanHead");
        QVERIFY(head);
        const QRectF bar = scene(head);
        QVERIFY2(qAbs(bar.top() - page.top()) <= 0.5, qPrintable(said(bar) + " / " + said(page)));
        // Nothing of the rows under it shows through.
        QCOMPARE(head->property("color").value<QColor>().alpha(), 255);
        QVERIFY(head->z() > 0);
        const QList<QQuickItem *> pinned = named("financePlanHeadCell");
        QCOMPARE(pinned.size(), 4);
        for (int i = 0; i < 4; ++i) {
            QCOMPARE(pinned.at(i)->property("text").toString(), titles.at(i));
            // Over its column: the sides of the cells of a row below.
            const QRectF title = scene(pinned.at(i));
            const QRectF below = scene(cells.at(4 * 30 + i));
            QVERIFY2(qAbs(title.left() - below.left()) <= 0.5 && qAbs(title.right() - below.right()) <= 0.5,
                     qPrintable(said(title) + " / " + said(below)));
            QVERIFY2(bar.adjusted(-0.5, -0.5, 0.5, 0.5).contains(title), qPrintable(said(title) + " / " + said(bar)));
            QCOMPARE(pinned.at(i)->property("color"), cells.at(i)->property("color"));
            // As large as the titles in the plan.
            QCOMPARE(pinned.at(i)->property("fontInfo").value<QJSValue>().property("pixelSize").toInt(),
                     cells.at(i)->property("fontInfo").value<QJSValue>().property("pixelSize").toInt());
        }
        checkGeometry(QString("%1x640, titles pinned").arg(width), true);

        // At the plan's end they are still there, above the last years, and
        // lie over nothing that comes after the plan.
        flick()->setProperty("contentY", last);
        settle();
        head = find("financePlanHead");
        QVERIFY(head);
        QVERIFY2(qAbs(scene(head).top() - page.top()) <= 0.5, qPrintable(said(scene(head))));
        const QRectF total = scene(cells.at(4 * 61));
        QVERIFY2(total.top() >= scene(head).bottom() && total.bottom() <= 640, qPrintable(said(total)));
        const QRectF assumption = scene(find("financeAssumption"));
        QVERIFY2(!assumption.intersects(scene(head)), qPrintable(said(assumption) + " / " + said(scene(head))));

        // Back at the top: the plan's own titles again.
        flick()->setProperty("contentY", 0);
        settle();
        QVERIFY(!find("financePlanHead"));
        m_finance->clear();
        unfocus();
    }

    // Tab walks menu button → calculation list → fields → menu button; the
    // keyboard types into the field it is in, with a decimal comma.
    void typingAndTabOrder() {
        setMode("finance");
        fill(Finance::Loan, {});
        unfocus();
        // Typing with no field does nothing (and changes no other mode).
        type("7");
        QCOMPARE(m_finance->inputs().value("loan.amount").toString(), QString());
        for (const char *name : {"key_nav", "key_fincalc", "field_loan_amount"}) {
            press(Qt::Key_Tab);
            QCOMPARE(focusName(), QString(name));
            QVERIFY2(ringOf(m_window->activeFocusItem()), name);
        }
        type("200000");
        press(Qt::Key_Tab);
        QCOMPARE(focusName(), QString("field_loan_rate"));
        type("3,5");
        press(Qt::Key_Tab);
        QCOMPARE(focusName(), QString("field_loan_years"));
        QVERIFY(ringOf(find("field_loan_years")));
        QVERIFY(!ringOf(find("field_loan_rate")));
        type("20");
        QCOMPARE(m_finance->inputs().value("loan.amount").toString(), QString("200000"));
        QCOMPARE(m_finance->inputs().value("loan.rate").toString(), QString("3,5"));
        QCOMPARE(textOf("financeResult"), QString("1,159.92"));
        QCOMPARE(rows(), QStringList({"Total paid = 278,380.66", "Total interest = 78,380.66"}));
        QVERIFY(!find("financeReason"));
        QCOMPARE(textOf("financeAssumption"),
                 QString("Monthly payments, interest charged monthly at one twelfth of the annual rate; "
                         "totals use the payment before rounding to cents."));
        press(Qt::Key_Tab);
        QCOMPARE(focusName(), QString("key_nav"));
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(focusName(), QString("field_loan_years"));
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(focusName(), QString("key_fincalc"));
        // Backspace and Escape in a field: Backspace edits, Escape leaves
        // the field's text alone; the field keeps the keyboard.
        click(find("field_loan_years"));
        QCOMPARE(focusName(), QString("field_loan_years"));
        press(Qt::Key_End);
        press(Qt::Key_Backspace);
        QCOMPARE(m_finance->inputs().value("loan.years").toString(), QString("2"));
        QCOMPARE(textOf("financeResult"), QString("8,640.54"));
        press(Qt::Key_Escape);
        QCOMPARE(focusName(), QString("field_loan_years"));
        QCOMPARE(m_finance->inputs().value("loan.years").toString(), QString("2"));
        type("0");
        QCOMPARE(textOf("financeResult"), QString("1,159.92"));

        // Compound interest: the compounding list comes after the fields.
        fill(Finance::Compound, {});
        unfocus();
        for (const char *name : {"key_nav", "key_fincalc", "field_compound_principal", "field_compound_rate",
                                 "field_compound_years", "key_compounding", "key_nav"}) {
            press(Qt::Key_Tab);
            QCOMPARE(focusName(), QString(name));
        }
        unfocus();
    }

    // Ctrl+C copies the main result, in a field only when nothing is
    // selected there; with a selection it copies the selection.
    void copyTakesTheResult() {
        setMode("finance");
        fill(Finance::Loan, {{"loan.amount", "200000"}, {"loan.rate", "3.5"}, {"loan.years", "20"}});
        unfocus();
        QGuiApplication::clipboard()->clear();
        press(Qt::Key_C, Qt::ControlModifier);
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), QString("1159.92"));
        QGuiApplication::clipboard()->clear();
        click(find("field_loan_years"));
        QCOMPARE(focusName(), QString("field_loan_years"));
        press(Qt::Key_C, Qt::ControlModifier);
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), QString("1159.92"));
        press(Qt::Key_A, Qt::ControlModifier);
        press(Qt::Key_C, Qt::ControlModifier);
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), QString("20"));
        // Ctrl+V pastes into the field, read with calc's paste rule.
        QGuiApplication::clipboard()->setText("200.000,00");
        click(find("field_loan_amount"));
        press(Qt::Key_A, Qt::ControlModifier);
        press(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(m_finance->inputs().value("loan.amount").toString(), QString("200.000,00"));
        QCOMPARE(textOf("financeResult"), QString("1,159.92"));
        // Outside a field Ctrl+V changes nothing.
        unfocus();
        QGuiApplication::clipboard()->setText("5");
        press(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(m_finance->inputs().value("loan.amount").toString(), QString("200.000,00"));
        // No result: nothing is copied over what is on the clipboard.
        m_finance->setInput("loan.years", "");
        settle();
        press(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("5"));
        QGuiApplication::clipboard()->clear();
    }

    // One case of each calculation, as the page shows it.
    void resultsOfEachCalculation() {
        setMode("finance");
        fill(Finance::Compound, {{"compound.principal", "10000"}, {"compound.rate", "5"}, {"compound.years", "10"}});
        QCOMPARE(textOf("financeResult"), QString("16,288.95"));
        QCOMPARE(rows(), QStringList({"Interest earned = 6,288.95"}));
        QVERIFY(find("key_compounding"));
        QCOMPARE(need("key_compounding")->property("displayText").toString(), QString("Yearly"));
        QCOMPARE(need("key_fincalc")->property("displayText").toString(), QString("Compound interest"));

        fill(Finance::Savings, {{"savings.deposit", "100"}, {"savings.rate", "6"}, {"savings.years", "10"}});
        QCOMPARE(need("key_fincalc")->property("displayText").toString(), QString("Savings plan"));
        QVERIFY(!find("key_compounding"));
        QCOMPARE(textOf("financeResult"), QString("16,387.93"));
        QCOMPARE(rows(), QStringList({"Total deposited = 12,000.00", "Interest earned = 4,387.93"}));
        QCOMPARE(need("field_savings_start")->property("placeholderText").toString(), QString("0"));

        fill(Finance::Depreciation, {{"depreciation.cost", "12000"}, {"depreciation.residual", "2000"},
                                     {"depreciation.life", "5"}, {"depreciation.after", "3"}});
        QCOMPARE(textOf("financeResult"), QString("2,000.00"));
        QCOMPARE(rows(), QStringList({"Per month = 166.67", "Book value after 3 years = 6,000.00"}));

        fill(Finance::Loan, {{"loan.amount", "200000"}, {"loan.rate", "3.5"}, {"loan.years", "20"}});
        QCOMPARE(textOf("financeResult"), QString("1,159.92"));
    }

    // A refused field shows a dash and the reason, and no number anywhere.
    void refusalShowsNoNumber() {
        setMode("finance");
        fill(Finance::Loan, {{"loan.amount", "200000"}, {"loan.rate", "3.5"}, {"loan.years", "20"}});
        QCOMPARE(textOf("financeResult"), QString("1,159.92"));
        click(find("field_loan_years"));
        press(Qt::Key_A, Qt::ControlModifier);
        type("7.3");
        QCOMPARE(textOf("financeResult"), QString("—"));
        QCOMPARE(textOf("financeReason"),
                 QString("The term must be a whole number of months (7.3 years are 87.6 months)"));
        QVERIFY(rows().isEmpty());
        // Nothing on the page outside the fields looks like an amount.
        static const QRegularExpression amount(QStringLiteral("[0-9],[0-9]{3}|\\.[0-9]{2}$"));
        QList<QQuickItem *> inPage;
        collect(flick(), inPage);
        for (QQuickItem *item : inPage) {
            if (!item->isVisible() || item->objectName().startsWith("field_") || item->objectName() == "financeReason")
                continue;
            QQuickItem *p = item->parentItem();
            bool inField = false;
            for (; p; p = p->parentItem())
                inField = inField || p->objectName().startsWith("field_");
            if (inField)
                continue;
            const QString text = item->property("text").toString();
            QVERIFY2(!amount.match(text).hasMatch(), qPrintable("a number is still shown: " + text));
        }
        // Empty and unclear fields too.
        press(Qt::Key_A, Qt::ControlModifier);
        press(Qt::Key_Backspace);
        QCOMPARE(textOf("financeResult"), QString("—"));
        QCOMPARE(textOf("financeReason"), QString("Enter the term"));
        type("20");
        QCOMPARE(textOf("financeResult"), QString("1,159.92"));
        m_finance->setInput("loan.amount", "200.000");
        settle();
        QCOMPARE(textOf("financeResult"), QString("—"));
        QCOMPARE(textOf("financeReason"), QString("“200.000” is unclear: type 200000 or 200"));
        fill(Finance::Depreciation, {{"depreciation.cost", "100"}, {"depreciation.residual", "200"},
                                     {"depreciation.life", "5"}});
        QCOMPARE(textOf("financeResult"), QString("—"));
        QCOMPARE(textOf("financeReason"), QString("The residual value cannot exceed the purchase cost"));
        unfocus();
    }

    // The calculation list by keyboard: the arrows choose, Space opens it,
    // Esc closes it with nothing chosen.
    void pickersByKeyboard() {
        setMode("finance");
        fill(Finance::Compound, {});
        unfocus();
        press(Qt::Key_Tab);
        press(Qt::Key_Tab);
        QCOMPARE(focusName(), QString("key_fincalc"));
        press(Qt::Key_Down);
        QCOMPARE(m_finance->calculation(), int(Finance::Loan));
        QVERIFY(find("field_loan_amount"));
        QQuickItem *picker = find("key_fincalc");
        QObject *popup = picker->property("popup").value<QObject *>();
        QVERIFY(popup);
        press(Qt::Key_Space);
        QTRY_VERIFY(popup->property("opened").toBool());
        press(Qt::Key_Escape);
        QTRY_VERIFY(!popup->property("visible").toBool());
        QCOMPARE(mode(), QString("finance"));
        QCOMPARE(m_finance->calculation(), int(Finance::Loan));
        // Opened by mouse, Esc goes through the window's popup closing.
        click(picker);
        QTRY_VERIFY(popup->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(root(), "closeTopPopup"));
        QTRY_VERIFY(!popup->property("visible").toBool());
        QCOMPARE(mode(), QString("finance"));
        unfocus();
    }

    // Nothing overlaps or is cut off at the smallest and the default size,
    // empty, filled and refused, and at the largest allowed values the page
    // scrolls instead of cutting the long numbers.
    void fitsTheWindow_data() {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("height");
        QTest::newRow("320x500") << 320 << 500;
        QTest::newRow("400x640") << 400 << 640;
        // 0.11.3: wide, with the plan beside the fields.
        QTest::newRow("760x640") << 760 << 640;
    }

    void fitsTheWindow() {
        QFETCH(int, width);
        QFETCH(int, height);
        setMode("finance");
        resize(width, height);
        const QString size = QString("%1x%2 ").arg(width).arg(height);
        const QVariantMap filled[] = {
            {{"compound.principal", "10000"}, {"compound.rate", "5"}, {"compound.years", "10"}},
            {{"loan.amount", "200000"}, {"loan.rate", "3.5"}, {"loan.years", "20"}},
            {{"savings.deposit", "100"}, {"savings.rate", "6"}, {"savings.years", "10"}, {"savings.start", "1000"}},
            {{"depreciation.cost", "12000"}, {"depreciation.residual", "2000"}, {"depreciation.life", "5"},
             {"depreciation.after", "3"}},
        };
        for (int c = 0; c < Finance::CalculationCount; ++c) {
            const QString name = size + Finance::calculations().at(c);
            fill(c, {});
            checkGeometry(name + ", empty");
            fill(c, filled[c]);
            QVERIFY(m_finance->ok());
            // 0.10.2: the plan year by year may make the page scroll.
            settle();
            checkGeometry(name + ", filled", flick()->property("interactive").toBool());
            QVariantMap wrong = filled[c];
            wrong.insert(wrong.firstKey(), "1,234,5");
            fill(c, wrong);
            QVERIFY(!m_finance->ok());
            checkGeometry(name + ", refused");
        }
        // The compounding list open.
        fill(Finance::Compound, filled[0]);
        QQuickItem *compounding = find("key_compounding");
        QVERIFY(compounding);
        QObject *list = compounding->property("popup").value<QObject *>();
        QVERIFY(list);
        click(compounding);
        QTRY_VERIFY(list->property("opened").toBool());
        closePopups();
        // Largest values: 58 digits wrap, the page scrolls, Tab still shows
        // every field.
        fill(Finance::Savings, {{"savings.deposit", "1e15"}, {"savings.rate", "100"}, {"savings.years", "100"},
                                {"savings.start", "1e15"}});
        QVERIFY(m_finance->ok());
        settle();
        QQuickItem *result = find("financeResult");
        QVERIFY(result);
        QVERIFY(result->property("lineCount").toInt() >= 2);
        const bool scrolls = flick()->property("interactive").toBool();
        checkGeometry(size + "largest savings", scrolls);
        unfocus();
    }

    // F-010: a picker reached with Tab scrolls into view like a field.
    void pickersScrollIntoView() {
        setMode("finance");
        fill(Finance::Compound, {});
        resize(320, 220);
        settle();
        QQuickItem *f = flick();
        QVERIFY(f->property("interactive").toBool());
        const auto visible = [this, f](const char *name) {
            QQuickItem *item = need(name);
            const QRectF r = item->mapRectToItem(f, QRectF(0, 0, item->width(), item->height()));
            return r.top() >= -0.5 && r.bottom() <= f->height() + 0.5;
        };
        f->setProperty("contentY", f->property("contentHeight").toReal() - f->height());
        settle();
        QVERIFY(!visible("key_fincalc"));
        need("key_fincalc")->forceActiveFocus(Qt::TabFocusReason);
        settle();
        QVERIFY(visible("key_fincalc"));
        f->setProperty("contentY", 0);
        settle();
        if (!visible("key_compounding")) {
            need("key_compounding")->forceActiveFocus(Qt::TabFocusReason);
            settle();
            QVERIFY(visible("key_compounding"));
        }
        unfocus();
    }

    // 0.10.4 (F-005, review of 0.10.3): bringing an item into view never
    // scrolls past the ends of the content, not even for an item below a
    // page that fits its window.
    void revealStaysInsideTheContent() {
        setMode("finance");
        resize(500, 900);
        fill(Finance::Compound, {});
        QQuickItem *f = flick();
        QVERIFY(!f->property("interactive").toBool());
        QQuickItem *content = f->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        QQuickItem below(content);
        below.setY(f->height() + 100);
        below.setSize(QSizeF(20, 20));
        QVERIFY(QMetaObject::invokeMethod(f->parentItem(), "reveal", Q_ARG(QVariant, QVariant::fromValue<QQuickItem *>(&below))));
        settle();
        QCOMPARE(f->property("contentY").toReal(), 0.0);
        f->setProperty("contentY", 0);
        unfocus();
    }

    // 0.10.2: "Clear" and Ctrl+Shift+Backspace empty the calculation shown;
    // the plan shows year by year and "Copy plan" copies it.
    void clearFieldsAndPlan() {
        setMode("finance");
        fill(Finance::Loan, {{"loan.amount", "10000"}, {"loan.rate", "12"}, {"loan.years", "2"}});
        QVERIFY(find("financePlan") && find("financePlan")->isVisible());
        QStringList cells;
        for (QQuickItem *item : allItems())
            if (item->objectName() == "financePlanCell" && item->isVisible())
                cells << item->property("text").toString();
        QCOMPARE(cells.size(), 16);
        QVERIFY(cells.contains("4,701.84") && cells.contains("Total") && cells.contains("Repayment"));
        QGuiApplication::clipboard()->clear();
        click(find("key_financeplancopy"));
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), m_finance->planText());
        QVERIFY(QGuiApplication::clipboard()->text().startsWith("Year\tInterest\tRepayment\tBalance\n1\t946.97"));
        QVERIFY(find("financePlanNote") && find("financePlanNote")->isVisible());
        m_finance->setInput("loan.rate", "6");
        QVERIFY(m_finance->inputs().value("loan.rate") == "6");
        m_finance->setInput("loan.rate", "12");
        settle();
        QVERIFY(!find("financePlanNote") || !find("financePlanNote")->isVisible());
        // Savings typed earlier stay.
        m_finance->setCalculation(Finance::Savings);
        m_finance->setInput("savings.deposit", "100");
        m_finance->setCalculation(Finance::Loan);
        settle();
        click(find("key_financeclear"));
        QVERIFY(!m_finance->inputs().contains("loan.amount"));
        QCOMPARE(m_finance->inputs().value("savings.deposit").toString(), QString("100"));
        QCOMPARE(textOf("financeResult"), QString("—"));
        QVERIFY(!find("financePlan") || !find("financePlan")->isVisible());
        QCOMPARE(focusName(), QString("field_loan_amount"));
        // The key, also from inside a field.
        type("5000");
        m_finance->setInput("loan.rate", "12");
        m_finance->setInput("loan.years", "2");
        settle();
        QVERIFY(m_finance->ok());
        press(Qt::Key_Backspace, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(!m_finance->inputs().contains("loan.amount"));
        QVERIFY(!m_finance->ok());
        QCOMPARE(focusName(), QString("field_loan_amount"));
        unfocus();
    }

    // 0.10.3 (I-002, FEAT-002): the plan's columns line up, a long amount
    // gets smaller instead of breaking between its digits, and a key typed
    // in a field changes the cells' texts without building them anew.
    void planTableLinesUp() {
        setMode("finance");
        resize(320, 700);
        fill(Finance::Loan, {{"loan.amount", "10000000000000"}, {"loan.rate", "5"}, {"loan.years", "30"}});
        QVERIFY(m_finance->ok());
        settle();
        const auto cellsNow = [this] {
            QList<QQuickItem *> cells;
            for (QQuickItem *item : allItems())
                if (item->objectName() == "financePlanCell" && item->isVisible())
                    cells << item;
            return cells;
        };
        const QList<QQuickItem *> cells = cellsNow();
        // Header, 30 years and Total, four columns each.
        QCOMPARE(cells.size(), 32 * 4);
        QSet<QPair<int, int>> columns;
        bool smaller = false;
        for (QQuickItem *cell : cells) {
            const QRectF r = cell->mapRectToScene(QRectF(0, 0, cell->width(), cell->height()));
            columns.insert({qRound(r.left()), qRound(r.width())});
            QCOMPARE(cell->property("lineCount").toInt(), 1);
            QVERIFY(cell->property("paintedWidth").toReal() <= cell->width() + 0.5);
            // The size Qt chose to fit (fontInfo), against the size asked for.
            const int shown = cell->property("fontInfo").value<QJSValue>().property("pixelSize").toInt();
            QVERIFY(shown > 0);
            smaller |= shown < cell->property("font").value<QFont>().pixelSize();
        }
        QCOMPARE(columns.size(), 4);
        QVERIFY(smaller);
        // 0.10.4 (I-001): a smaller amount stands on the line of its row.
        QMap<QQuickItem *, QList<qreal>> baselines;
        for (QQuickItem *cell : cells)
            baselines[cell->parentItem()] << cell->mapToScene(QPointF(0, cell->baselineOffset())).y();
        QCOMPARE(baselines.size(), 32);
        for (const QList<qreal> &row : std::as_const(baselines)) {
            const auto ends = std::minmax_element(row.begin(), row.end());
            QVERIFY2(*ends.second - *ends.first <= 0.75,
                     qPrintable(QString("baselines of one row differ by %1").arg(*ends.second - *ends.first)));
        }
        // 0.11.2: every amount is on one line here, so every row is as high
        // as the header's (a smaller amount left its row twice as high).
        const qreal headerHeight = cells.first()->parentItem()->height();
        for (QQuickItem *cell : cells)
            QCOMPARE(cell->parentItem()->height(), headerHeight);
        // F-002 (review of 0.10.3): the scroll bar lies right of the plan.
        QObject *bar = root()->findChild<QObject *>("financeScrollBar");
        if (bar && bar->property("visible").toBool()) {
            auto *barItem = qobject_cast<QQuickItem *>(bar);
            const qreal barLeft = barItem->mapToScene(QPointF(0, 0)).x();
            for (QQuickItem *cell : cells)
                QVERIFY(cell->mapRectToScene(QRectF(0, 0, cell->width(), cell->height())).right() <= barLeft + 0.5);
        }
        // Another amount, the same years: the same cells, new texts.
        const QString before = cells.at(5)->property("text").toString();
        QList<QPointer<QQuickItem>> kept;
        for (QQuickItem *cell : cells)
            kept << cell;
        m_finance->setInput("loan.amount", "20000000000000");
        settle();
        QCOMPARE(cellsNow(), cells);
        for (const QPointer<QQuickItem> &cell : std::as_const(kept))
            QVERIFY(cell);
        QVERIFY(cells.at(5)->property("text").toString() != before);
        // Other years: as many rows as years.
        m_finance->setInput("loan.years", "2");
        settle();
        QCOMPARE(cellsNow().size(), 4 * 4);
        unfocus();
    }

    // 0.10.4 (CodeRabbit on the baseline change): an amount too long even at
    // half the size wraps, and then its row grows; no row reaches into the
    // next one.
    void planRowsGrowWhenAnAmountWraps() {
        setMode("finance");
        resize(320, 700);
        // The largest savings: balances of up to 58 digits.
        fill(Finance::Savings, {{"savings.deposit", "1e15"}, {"savings.rate", "100"}, {"savings.years", "100"},
                                {"savings.start", "1e15"}});
        QVERIFY(m_finance->ok());
        settle();
        QMap<QQuickItem *, QRectF> rows;
        bool wrapped = false;
        for (QQuickItem *item : allItems()) {
            if (item->objectName() != "financePlanCell" || !item->isVisible())
                continue;
            wrapped |= item->property("lineCount").toInt() > 1;
            const QRectF r = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
            QRectF &row = rows[item->parentItem()];
            row = row.isNull() ? r : row.united(r);
        }
        QCOMPARE(rows.size(), 102);
        QVERIFY(wrapped);
        QList<QRectF> ordered = rows.values();
        std::sort(ordered.begin(), ordered.end(), [](const QRectF &a, const QRectF &b) { return a.top() < b.top(); });
        for (int i = 0; i + 1 < ordered.size(); ++i)
            QVERIFY2(ordered.at(i).bottom() <= ordered.at(i + 1).top() + 0.5,
                     qPrintable(QString("row %1 reaches %2 into the next").arg(i)
                                    .arg(ordered.at(i).bottom() - ordered.at(i + 1).top())));
        unfocus();
    }

    // 0.10.3 (I-001): a long page has a scroll bar, and a mouse wheel notch
    // moves it three lines at once.
    void pageScrollsWithTheWheel() {
        setMode("finance");
        resize(400, 300);
        fill(Finance::Loan, {{"loan.amount", "10000"}, {"loan.rate", "5"}, {"loan.years", "40"}});
        settle();
        QQuickItem *f = flick();
        QVERIFY(f->property("interactive").toBool());
        QObject *bar = root()->findChild<QObject *>("financeScrollBar");
        QVERIFY(bar);
        QVERIFY(bar->property("visible").toBool());
        f->setProperty("contentY", 0);
        settle();
        const QPointF inside = f->mapToScene(QPointF(f->width() / 2, f->height() - 10));
        QWheelEvent event(inside, m_window->mapToGlobal(inside), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false, Qt::MouseEventNotSynthesized, QPointingDevice::primaryPointingDevice());
        QCoreApplication::sendEvent(m_window, &event);
        // 0.11.2: the bar shows while the wheel turns (to a scroll bar, a
        // view moved by hand does not scroll), and lets go a moment later.
        // Read before any event is processed: the 300 ms that it stays
        // active run on the clock, and settle() may take longer than that
        // on a busy machine.
        QVERIFY(bar->property("active").toBool());
        settle();
        const qreal row = qRound(m_theme->fontSize() * 1.6);
        QCOMPARE(f->property("contentY").toReal(), row * 3);
        QTRY_VERIFY(!bar->property("active").toBool());
        f->setProperty("contentY", 0);
        settle();
        unfocus();
    }

    // F-006: with the help open, Ctrl+Shift+Backspace clears nothing.
    void clearKeyWaitsBehindTheHelp() {
        setMode("finance");
        resize(500, 700);
        fill(Finance::Loan, {{"loan.amount", "10000"}, {"loan.rate", "5"}, {"loan.years", "2"}});
        unfocus();
        press(Qt::Key_F1);
        QObject *help = root()->findChild<QObject *>("help");
        QTRY_VERIFY(help->property("visible").toBool());
        press(Qt::Key_Backspace, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(m_finance->inputs().value("loan.amount").toString(), QString("10000"));
        press(Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());
        press(Qt::Key_Backspace, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(!m_finance->inputs().contains("loan.amount"));
        unfocus();
    }

    // The help lists Finance's keys and the Alt keys.
    void helpNamesFinance() {
        QObject *help = root()->findChild<QObject *>("help");
        QVERIFY(help);
        QStringList titles;
        QString everywhere, financeKeys;
        for (const QVariant &section : help->property("sections").toList()) {
            const QVariantMap map = section.toMap();
            titles << map.value("title").toString();
            for (const QVariant &row : map.value("rows").toList()) {
                const QString line = row.toList().value(0).toString() + " — " + row.toList().value(1).toString();
                if (titles.last() == "Everywhere")
                    everywhere += line + "\n";
                if (titles.last() == "Finance")
                    financeKeys += line + "\n";
            }
        }
        // Finance is the last mode; the sheets of the modes follow (0.12.0).
        QCOMPARE(titles.at(titles.size() - 2), QString("Finance"));
        QCOMPARE(titles.last(), QString("Sheets and the converter's list"));
        QVERIFY(financeKeys.contains("Enter, Ctrl+Enter"));
        QVERIFY(everywhere.contains("Alt+1 … Alt+6") && everywhere.contains("Finance"));
        QVERIFY(financeKeys.contains("Tab / Shift+Tab") && financeKeys.contains("Ctrl+C"));
        // F-006: and the keys of 0.10.2.
        QVERIFY(financeKeys.contains("Ctrl+Shift+Backspace") && financeKeys.contains("Copy plan"));
        QVERIFY(!financeKeys.contains("Ctrl+H"));
    }
};

CALC_TEST(FinanceUiTests)
#include "test_ui_finance.moc"
