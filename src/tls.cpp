#include "tls.h"

#include <QCoreApplication>
#include <QList>
#include <QPointer>
#include <QSslConfiguration>
#include <QThreadPool>
#include <QUrl>

#include <utility>

namespace Tls {

namespace {

struct Waiting {
    QPointer<QObject> context;
    std::function<void()> then;
};

enum class State { Untouched, Reading, Read };

State s_state = State::Untouched;
QList<Waiting> s_waiting;
std::function<void()> s_reader;
// Counts the readers set: one that ends later says nothing about the next.
unsigned s_round = 0;

void allRead(unsigned round) {
    if (round != s_round)
        return;
    s_state = State::Read;
    // One that runs may ask again; it is then ready.
    const QList<Waiting> waiting = std::exchange(s_waiting, {});
    for (const Waiting &w : waiting)
        if (w.context)
            w.then();
}

} // namespace

bool ready(const QUrl &url) {
    return url.scheme() != QLatin1String("https") || s_state == State::Read;
}

void whenReady(QObject *context, std::function<void()> then) {
    s_waiting.append({context, std::move(then)});
    if (s_state == State::Reading)
        return;
    if (s_state == State::Read) {
        QMetaObject::invokeMethod(qApp, [round = s_round] { allRead(round); }, Qt::QueuedConnection);
        return;
    }
    s_state = State::Reading;
    // The application waits for its thread pool before it ends.
    QThreadPool::globalInstance()->start([reader = s_reader, round = s_round] {
        if (reader)
            reader();
        else
            QSslConfiguration::defaultConfiguration();
        QMetaObject::invokeMethod(qApp, [round] { allRead(round); }, Qt::QueuedConnection);
    });
}

void setReader(std::function<void()> reader) {
    ++s_round;
    s_reader = std::move(reader);
    s_state = State::Untouched;
    s_waiting.clear();
}

} // namespace Tls
