#include "session.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include "calcengine.h"
#include "converter.h"
#include "programmer.h"

namespace {

constexpr QFileDevice::Permissions OwnerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner;

QString defaultDir(const QString &stateDir) {
    if (!stateDir.isEmpty())
        return stateDir;
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (state.isEmpty())
        state = QDir::homePath() + QStringLiteral("/.local/state");
    return state + QStringLiteral("/calc");
}

} // namespace

Session::Session(CalcEngine *calc, ProgrammerEngine *programmer, Converter *converter,
                 const QString &stateDir, QObject *parent)
    : QObject(parent), m_calc(calc), m_programmer(programmer), m_converter(converter),
      m_dir(defaultDir(stateDir)), m_lock(m_dir + QStringLiteral("/session.json.lock")) {
    // A lock left by a crashed calc is detected by its process id, never by
    // age, so a calc that stays open for days keeps it.
    m_lock.setStaleLockTime(0);
    QDir().mkpath(m_dir);
    // A second calc reads what was saved but never writes, and never moves
    // a file aside that the first one is using.
    m_writable = m_lock.tryLock(0);
    if (!m_writable && m_lock.error() != QLockFile::LockFailedError)
        qWarning("calc: cannot lock %s, history and memory are not saved this time", qPrintable(m_dir));

    m_timer.setSingleShot(true);
    m_timer.setInterval(SaveDelayMs);
    connect(&m_timer, &QTimer::timeout, this, &Session::flush);

    load();

    connect(m_calc, &CalcEngine::stateChanged, this, &Session::scheduleSave);
    connect(m_programmer, &ProgrammerEngine::stateChanged, this, &Session::scheduleSave);
    connect(m_converter, &Converter::categoryChanged, this, &Session::scheduleSave);
    connect(this, &Session::modeChanged, this, &Session::scheduleSave);
}

Session::~Session() {
    m_timer.stop();
    flush();
}

QStringList Session::modes() {
    return {QStringLiteral("standard"), QStringLiteral("scientific"), QStringLiteral("programmer"),
            QStringLiteral("date"), QStringLiteral("converter")};
}

void Session::setMode(const QString &mode) {
    if (mode == m_mode || !modes().contains(mode))
        return;
    m_mode = mode;
    emit modeChanged();
}

QString Session::filePath() const {
    return m_dir + QStringLiteral("/session.json");
}

void Session::load() {
    QFile file(filePath());
    if (!file.exists())
        return;
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("calc: cannot read %s, history and memory are not saved this time",
                 qPrintable(filePath()));
        m_writable = false;
        return;
    }
    const QByteArray data = file.readAll();
    file.close();

    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(data, &error);
    const QJsonObject root = document.object();
    if (error.error != QJsonParseError::NoError || !document.isObject()
        || root.value(QStringLiteral("version")).toInt() != Version) {
        if (m_writable)
            m_writable = moveAside();
        return;
    }

    const QString mode = root.value(QStringLiteral("mode")).toString();
    if (modes().contains(mode))
        m_mode = mode;
    // setCategory ignores anything out of range.
    m_converter->setCategory(root.value(QStringLiteral("converterCategory")).toInt(-1));
    m_calc->restoreState(root.value(QStringLiteral("calculator")).toObject());
    m_programmer->restoreState(root.value(QStringLiteral("programmer")).toObject());
    m_written = serialize();
}

// Keeps an unreadable file for a look later, under a name that does not
// replace an earlier one.
bool Session::moveAside() {
    QString target = filePath() + QStringLiteral(".broken");
    if (QFileInfo::exists(target))
        target += QDateTime::currentDateTime().toString(QStringLiteral("-yyyyMMdd-HHmmss-zzz"));
    if (!QFile::rename(filePath(), target)) {
        qWarning("calc: %s is unreadable and cannot be moved aside, history and memory are not saved",
                 qPrintable(filePath()));
        return false;
    }
    qWarning("calc: %s was unreadable, kept as %s", qPrintable(filePath()), qPrintable(target));
    m_brokenPath = target;
    return true;
}

void Session::scheduleSave() {
    // At most SaveDelayMs after the first change, however busy the keys are.
    if (!m_timer.isActive())
        m_timer.start(SaveDelayMs);
}

QByteArray Session::serialize() const {
    const QJsonObject root {
        {QStringLiteral("version"), Version},
        {QStringLiteral("mode"), m_mode},
        {QStringLiteral("converterCategory"), m_converter->category()},
        {QStringLiteral("calculator"), m_calc->saveState()},
        {QStringLiteral("programmer"), m_programmer->saveState()},
    };
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool Session::flush() {
    if (!m_writable)
        return false;
    const QByteArray data = serialize();
    if (data == m_written)
        return true;
    QString error;
    QSaveFile file(filePath());
    if (!QDir().mkpath(m_dir)) {
        error = QStringLiteral("cannot create the folder");
    } else if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
    } else {
        // The temporary file gets the owner-only rights before the history
        // is in it, and the rename keeps them.
        file.setPermissions(OwnerOnly);
        if (file.write(data) != data.size() || !file.commit())
            error = file.errorString();
    }
    if (!error.isEmpty()) {
        // Reported once per run of failures, and tried again later rather
        // than only at the next key (a full disk may get space back).
        if (!m_failing)
            qWarning("calc: cannot save %s (%s), trying again", qPrintable(filePath()), qPrintable(error));
        m_failing = true;
        m_timer.start(RetryDelayMs);
        return false;
    }
    QFile::setPermissions(filePath(), OwnerOnly);
    m_written = data;
    m_failing = false;
    return true;
}
