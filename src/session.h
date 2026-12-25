#pragma once

#include <QByteArray>
#include <QFileSystemWatcher>
#include <QJsonObject>
#include <QLockFile>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

class CalcEngine;
class Converter;
class ModeSheets;
class Notepad;
class ProgrammerEngine;

// Keeps what should survive closing calc: the history and memory of the
// calculator, the programmer memory, the last mode and the converter
// category. It reads them back when it is created and writes them to
// $XDG_STATE_HOME/calc/session.json (~/.local/state/calc/session.json)
// shortly after every change, not only on exit, so a crash or a frozen
// laptop loses at most the last fraction of a second.
//
// The file is written atomically and readable by its owner only. A file this
// version cannot read (damaged, or from a newer calc) is moved aside to
// session.json.broken instead of being overwritten, and calc starts empty.
//
// Only one calc runs: the first one holds session.json.lock. A second start
// finds the lock taken (otherInstance()), asks the first one to come to the
// front (requestRaise()) and quits; the first one watches its folder and
// emits raiseRequested(). Should a second one run anyway, it shows what was
// saved but writes nothing, so two windows never overwrite each other.
// A failed save is reported once and retried every RetryDelayMs.
//
// The Standard notepad (its text and "this time" answers) is saved too, once
// attachNotepad() has connected it; a file from 0.3.0 has none and opens an
// empty notepad. Since version 2 the notepad holds every sheet; a version 1
// file (0.9.0 and before) opens as one sheet "Sheet 1". A calc that only
// knows version 1 moves a version 2 file aside as .broken, so no sheet is
// ever lost by going back to an older calc. Version 3 (0.12.0) adds the tabs
// of the other modes and the converter's list (attachSheets()); a version 2
// file opens with one empty tab in each.
class Session : public QObject {
    Q_OBJECT
    // One of modes() ("standard", "simple", "scientific", …); QML opens it
    // at start and writes every mode change back.
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)
    // A further window that keeps nothing (G214).
    Q_PROPERTY(bool scratch READ scratch CONSTANT)
    // 0.12.1 (F-021): the last save failed (a full or read-only disk); the
    // window says so and asks before it closes. Tried again meanwhile.
    Q_PROPERTY(bool saveFailed READ saveFailed NOTIFY saveFailedChanged)
    Q_PROPERTY(bool cannotSaveThisRun READ cannotSaveThisRun CONSTANT)

public:
    // 2 since the notepad has sheets (G154), 3 since the other modes have
    // tabs (0.12.0); files of version 1 and 2 are read too.
    static constexpr int Version = 3;
    // Scratch (0.12.0, G214): a further window ("calc --new-window"). It
    // reads no state, takes no lock, writes nothing and asks no calc to
    // come forward.
    enum class Kind { Normal, Scratch };
    // How long after a change the file is written, at the latest.
    static constexpr int SaveDelayMs = 400;
    static constexpr int RetryDelayMs = 5000;

    // An empty stateDir means $XDG_STATE_HOME/calc, or ~/.local/state/calc.
    Session(CalcEngine *calc, ProgrammerEngine *programmer, Converter *converter,
            const QString &stateDir = {}, QObject *parent = nullptr);
    Session(CalcEngine *calc, ProgrammerEngine *programmer, Converter *converter,
            const QString &stateDir, Kind kind, QObject *parent = nullptr);
    // Writes any pending change.
    ~Session() override;

    QString mode() const { return m_mode; }
    void setMode(const QString &mode);

    QString filePath() const;
    // Where an unreadable file was moved, or empty.
    QString brokenFilePath() const { return m_brokenPath; }
    // False when another calc holds the lock or the file could not be read
    // or moved aside: then this one never writes.
    bool saving() const { return m_writable; }

    // Writes the file now if anything changed since the last write. Returns
    // false when it could not be written.
    Q_INVOKABLE bool flush();
    // True while a save fails, and for the whole run when this calc should
    // save but cannot from the start (lock, read or move-aside failed); a
    // second calc, which never saves on purpose, is not counted.
    bool saveFailed() const { return m_failing || m_cannotSave; }
    bool cannotSaveThisRun() const { return m_cannotSave; }
    // True while a change waits to be written (or a failed write to be
    // tried again).
    bool saveScheduled() const { return m_timer.isActive(); }

    static QStringList modes();

    // Restores the notepad from the file and saves it from now on.
    void attachNotepad(Notepad *notepad);
    // The same for the tabs of the other modes and the converter's list.
    void attachSheets(ModeSheets *sheets);
    bool scratch() const { return m_kind == Kind::Scratch; }

    // The process id of the calc that holds the lock, or 0 when this one
    // holds it (or nobody could be found).
    qint64 otherInstance() const;
    // The same before there is a session, so that a second start does not
    // load anything first (0.17.0). 0 also when it cannot be told: then
    // otherInstance() decides.
    static qint64 runningInstance(const QString &stateDir = {});
    // Audit R05: called when otherInstance() found no other calc although
    // this one could not take the lock at its start (the calc before it was
    // still closing, or a lock file without a process id was left by a calc
    // that died while starting). Takes the lock now and reads the file
    // again, which the other calc may have written last; from then on this
    // calc saves. A lock somebody still holds is never taken: then this calc
    // says that it cannot save (saveFailed()). True when this calc saves.
    bool retakeLock();
    // Asks the calc that holds the lock in stateDir to come to the front.
    static bool requestRaise(const QString &stateDir = {});
    static QString stateDirectory(const QString &stateDir = {});

signals:
    void modeChanged();
    void saveFailedChanged();
    // A second calc was started; the window should come to the front.
    void raiseRequested();

private:
    void load();
    void scheduleSave();
    QByteArray serialize() const;
    bool moveAside();
    void checkRaiseRequest();
    bool takeOverForeignLock();
    void watchForRaise();

    CalcEngine *m_calc;
    ProgrammerEngine *m_programmer;
    Converter *m_converter;
    Notepad *m_notepad = nullptr;
    // The notepad as read from the file, then as of its last change (written
    // back unchanged by a session without a notepad).
    QJsonObject m_savedNotepad;
    // The same for the other modes' tabs (ModeSheets).
    QJsonObject m_savedSheets;
    ModeSheets *m_sheets = nullptr;
    Kind m_kind = Kind::Normal;
    QFileSystemWatcher m_watcher;
    QString m_dir;
    QString m_mode = QStringLiteral("standard");
    QString m_brokenPath;
    QTimer m_timer;
    QLockFile m_lock;
    QByteArray m_written;
    bool m_failing = false;
    // False when another calc holds the lock, or a file exists that could
    // neither be read nor moved aside: then nothing is written, so nothing
    // is ever destroyed.
    bool m_writable = true;
    bool m_cannotSave = false;
};
