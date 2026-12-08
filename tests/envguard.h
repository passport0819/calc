#pragma once

#include <QByteArray>
#include <QtGlobal>

// Sets (or unsets) an environment variable for one scope and puts the old
// state back when the scope ends, also when a QCOMPARE/QVERIFY returns early.
// All test classes run in one process, so a variable left changed by a failed
// test would leak into every class after it.
class EnvGuard {
public:
    EnvGuard(const char *name, const QByteArray &value, bool unset = false)
        : m_name(name), m_had(qEnvironmentVariableIsSet(name)), m_old(qgetenv(name)) {
        if (unset)
            qunsetenv(name);
        else
            qputenv(name, value);
    }
    ~EnvGuard() {
        if (m_had)
            qputenv(m_name, m_old);
        else
            qunsetenv(m_name);
    }
    EnvGuard(const EnvGuard &) = delete;
    EnvGuard &operator=(const EnvGuard &) = delete;

private:
    const char *m_name;
    bool m_had;
    QByteArray m_old;
};
