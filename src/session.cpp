#include "session.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSysInfo>
#include <QThread>

#include "calcengine.h"
#include "converter.h"
#include "modesheets.h"
#include "notepad.h"
#include "programmer.h"

namespace {

constexpr QFileDevice::Permissions OwnerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner;

const QString RaiseFile = QStringLiteral("raise-request");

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
    : Session(calc, programmer, converter, stateDir, Kind::Normal, parent) {}

Session::Session(CalcEngine *calc, ProgrammerEngine *programmer, Converter *converter,
                 const QString &stateDir, Kind kind, QObject *parent)
    : QObject(parent), m_calc(calc), m_programmer(programmer), m_converter(converter), m_kind(kind),
      m_dir(defaultDir(stateDir)), m_lock(m_dir + QStringLiteral("/session.json.lock")) {
    // A lock left by a crashed calc is detected by its process id, never by
    // age, so a calc that stays open for days keeps it.
    m_lock.setStaleLockTime(0);
    if (m_kind == Kind::Scratch) {
        // Nothing read, nothing locked, nothing written, nobody watched.
        m_writable = false;
        return;
    }
    QDir().mkpath(m_dir);
    // A second calc reads what was saved but never writes, and never moves
    // a file aside that the first one is using.
    m_writable = m_lock.tryLock(0);
    if (!m_writable && m_lock.error() == QLockFile::LockFailedError && takeOverForeignLock())
        m_writable = m_lock.tryLock(0);
    if (!m_writable && m_lock.error() != QLockFile::LockFailedError) {
        m_cannotSave = true;
        qWarning("calc: cannot lock %s, history and memory are not saved this time", qPrintable(m_dir));
    }

    m_timer.setSingleShot(true);
    m_timer.setInterval(SaveDelayMs);
    connect(&m_timer, &QTimer::timeout, this, &Session::flush);

    load();

    connect(m_calc, &CalcEngine::stateChanged, this, &Session::scheduleSave);
    connect(m_programmer, &ProgrammerEngine::stateChanged, this, &Session::scheduleSave);
    connect(m_converter, &Converter::categoryChanged, this, &Session::scheduleSave);
    connect(this, &Session::modeChanged, this, &Session::scheduleSave);

    // Also when this calc cannot save: it is still the one that runs.
    if (m_lock.isLocked())
        watchForRaise();
}

void Session::watchForRaise() {
    // A request left behind by a start while no calc ran is stale.
    QFile::remove(m_dir + QLatin1Char('/') + RaiseFile);
    m_watcher.addPath(m_dir);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &Session::checkRaiseRequest,
            Qt::UniqueConnection);
}

bool Session::retakeLock() {
    if (m_kind == Kind::Scratch || m_lock.isLocked())
        return m_writable;
    if (m_cannotSave)
        return false;
    bool taken = m_lock.tryLock(0);
    if (!taken && m_lock.error() == QLockFile::LockFailedError) {
        // Still without a process id after otherInstance() waited for it:
        // nobody is writing one. removeStaleLockFile() removes the file
        // only when it can take the flock itself, so never the lock of a
        // calc that runs (or is starting this very moment).
        qint64 pid = 0;
        QString host, app;
        if ((!m_lock.getLockInfo(&pid, &host, &app) || pid <= 0) && m_lock.removeStaleLockFile())
            taken = m_lock.tryLock(0);
    }
    if (!taken) {
        m_cannotSave = true;
        qWarning("calc: cannot lock %s, history and memory are not saved this time", qPrintable(m_dir));
        emit saveFailedChanged();
        return false;
    }
    m_writable = true;
    // What the other calc wrote last; an unreadable file is moved aside now,
    // as at any start.
    load();
    if (m_cannotSave)
        emit saveFailedChanged();
    watchForRaise();
    return m_writable;
}

// Qt asks whether the process in a lock is alive only when the lock names
// this machine's hostname, so a lock written under another name (the
// hostname changed after a crash, or the state folder came back from a
// backup) would keep every calc from starting. The calc that holds a lock
// also holds an flock on it for as long as it runs, and removeStaleLockFile()
// removes the file only when it can take that flock itself: a lock from a
// calc that really runs, here or on another machine sharing the home folder,
// is never removed. A lock without its process id yet belongs to a calc
// that is starting this very moment and is left alone.
bool Session::takeOverForeignLock() {
    qint64 pid = 0;
    QString host, app;
    if (!m_lock.getLockInfo(&pid, &host, &app) || pid <= 0 || host.isEmpty()
        || host == QSysInfo::machineHostName())
        return false;
    if (!m_lock.removeStaleLockFile())
        return false;
    qWarning("calc: removed a lock left by process %lld on \"%s\", which no longer holds it",
             pid, qPrintable(host));
    return true;
}

QString Session::stateDirectory(const QString &stateDir) {
    return defaultDir(stateDir);
}

qint64 Session::otherInstance() const {
    // A scratch window runs beside the others (G214).
    if (m_lock.isLocked() || m_kind == Kind::Scratch)
        return 0;
    // A calc starting at the same moment may have created the lock file but
    // not yet written its process id: look again for a moment.
    for (int attempt = 0; attempt < 10; ++attempt) {
        qint64 pid = 0;
        QString host, app;
        if (m_lock.getLockInfo(&pid, &host, &app) && pid > 0)
            return pid;
        if (!QFileInfo::exists(m_dir + QStringLiteral("/session.json.lock")))
            return 0;
        QThread::msleep(20);
    }
    return 0;
}

qint64 Session::runningInstance(const QString &stateDir) {
    const QString path = defaultDir(stateDir) + QStringLiteral("/session.json.lock");
    if (!QFileInfo::exists(path))
        return 0;
    QLockFile lock(path);
    lock.setStaleLockTime(0);
    // Nobody holds it: a crashed calc left it.
    if (lock.tryLock(0))
        return 0;
    qint64 pid = 0;
    QString host, app;
    // Under another machine's name it may be left over (takeOverForeignLock).
    if (lock.error() != QLockFile::LockFailedError || !lock.getLockInfo(&pid, &host, &app) || pid <= 0
        || host != QSysInfo::machineHostName())
        return 0;
    return pid;
}

bool Session::requestRaise(const QString &stateDir) {
    QFile file(defaultDir(stateDir) + QLatin1Char('/') + RaiseFile);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    file.write(QByteArray::number(QCoreApplication::applicationPid()));
    return true;
}

void Session::checkRaiseRequest() {
    if (QFile::remove(m_dir + QLatin1Char('/') + RaiseFile))
        emit raiseRequested();
}

void Session::attachSheets(ModeSheets *sheets) {
    m_sheets = sheets;
    m_sheets->restoreState(m_savedSheets);
    m_written = serialize();
    // Copied at every change, as the notepad is.
    connect(m_sheets, &ModeSheets::stateChanged, this, [this, sheets] {
        m_savedSheets = sheets->saveState();
        scheduleSave();
    });
    connect(m_sheets, &QObject::destroyed, this, [this] { m_sheets = nullptr; });
}

void Session::attachNotepad(Notepad *notepad) {
    m_notepad = notepad;
    m_notepad->restoreState(m_savedNotepad);
    m_written = serialize();
    // The notepad's state is copied at every change, so the session never
    // needs the notepad itself again: it may be gone before the session
    // writes for the last time.
    connect(m_notepad, &Notepad::stateChanged, this, [this, notepad] {
        m_savedNotepad = notepad->saveState();
        scheduleSave();
    });
    connect(m_notepad, &QObject::destroyed, this, [this] { m_notepad = nullptr; });
}

Session::~Session() {
    m_timer.stop();
    flush();
}

QStringList Session::modes() {
    return {QStringLiteral("standard"), QStringLiteral("simple"), QStringLiteral("scientific"),
            QStringLiteral("programmer"), QStringLiteral("date"), QStringLiteral("converter"),
            QStringLiteral("finance")};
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
        if (m_writable)
            m_cannotSave = true;
        m_writable = false;
        return;
    }
    const QByteArray data = file.readAll();
    file.close();

    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(data, &error);
    const QJsonObject root = document.object();
    // Version 1 (up to 0.9.0) has one notepad, which Notepad::restoreState
    // opens as one sheet; a newer version is moved aside, never read in part.
    const int version = root.value(QStringLiteral("version")).toInt();
    if (error.error != QJsonParseError::NoError || !document.isObject() || version < 1 || version > Version) {
        if (m_writable) {
            m_writable = moveAside();
            m_cannotSave = !m_writable;
        }
        return;
    }

    const QString mode = root.value(QStringLiteral("mode")).toString();
    if (modes().contains(mode))
        m_mode = mode;
    // setCategory ignores anything out of range.
    m_converter->setCategory(root.value(QStringLiteral("converterCategory")).toInt(-1));
    m_calc->restoreState(root.value(QStringLiteral("calculator")).toObject());
    m_programmer->restoreState(root.value(QStringLiteral("programmer")).toObject());
    m_savedNotepad = root.value(QStringLiteral("notepad")).toObject();
    // Since version 3 (0.12.0); an older file has none and every mode
    // starts with one empty "Sheet 1".
    m_savedSheets = root.value(QStringLiteral("sheets")).toObject();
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
    // A scratch pad never writes; its timer is not even connected.
    if (m_kind == Kind::Scratch)
        return;
    // At most SaveDelayMs after the first change, however busy the keys are.
    if (!m_timer.isActive())
        m_timer.start(SaveDelayMs);
}

QByteArray Session::serialize() const {
    QJsonObject root {
        {QStringLiteral("version"), Version},
        {QStringLiteral("mode"), m_mode},
        {QStringLiteral("converterCategory"), m_converter->category()},
        {QStringLiteral("calculator"), m_calc->saveState()},
        {QStringLiteral("programmer"), m_programmer->saveState()},
    };
    if (!m_savedNotepad.isEmpty())
        root.insert(QStringLiteral("notepad"), m_savedNotepad);
    if (!m_savedSheets.isEmpty())
        root.insert(QStringLiteral("sheets"), m_savedSheets);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool Session::flush() {
    if (!m_writable)
        return false;
    const QByteArray data = serialize();
    if (data == m_written) {
        // What could not be saved was taken back: the file holds what the
        // window shows.
        if (m_failing) {
            m_failing = false;
            emit saveFailedChanged();
        }
        return true;
    }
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
        if (!m_failing) {
            qWarning("calc: cannot save %s (%s), trying again", qPrintable(filePath()), qPrintable(error));
            m_failing = true;
            emit saveFailedChanged();
        }
        m_timer.start(RetryDelayMs);
        return false;
    }
    QFile::setPermissions(filePath(), OwnerOnly);
    m_written = data;
    if (m_failing) {
        m_failing = false;
        emit saveFailedChanged();
    }
    return true;
}
