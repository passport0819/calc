#pragma once

#include <functional>

class QObject;
class QUrl;

// Qt reads all certificates of the system before the first https request of
// a program, about 200 ms, in the thread that asks: the window would stand
// still for it. So calc has it done in another thread before it asks
// (0.17.0): the exchange rates once a day, right after the start, and the
// first line for the AI. Everything here is for the main thread.
namespace Tls {

// A request to url can go out now without that wait: no https, or the
// certificates have been read.
bool ready(const QUrl &url);
// Runs `then` from the event loop once they have been read (any number may
// wait); not at all when context is gone by then.
void whenReady(QObject *context, std::function<void()> then);
// What reads them, for the tests; nullptr: Qt.
void setReader(std::function<void()> reader);

} // namespace Tls
