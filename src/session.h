#pragma once

#include <QByteArray>
#include <QLockFile>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

class CalcEngine;
class Converter;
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
// Only one running calc saves: the first one holds session.json.lock. A
// second window shows what was saved but writes nothing, so two windows never
// overwrite each other (a history cleared in one would come back otherwise).
// A failed save is reported once and retried every RetryDelayMs.
class Session : public QObject {
    Q_OBJECT
    // "standard", "scientific", "programmer", "date" or "converter"; QML
    // opens it at start and writes every mode change back.
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)

public:
    static constexpr int Version = 1;
    // How long after a change the file is written, at the latest.
    static constexpr int SaveDelayMs = 400;
    static constexpr int RetryDelayMs = 5000;

    // An empty stateDir means $XDG_STATE_HOME/calc, or ~/.local/state/calc.
    Session(CalcEngine *calc, ProgrammerEngine *programmer, Converter *converter,
            const QString &stateDir = {}, QObject *parent = nullptr);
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
    bool flush();

    static QStringList modes();

signals:
    void modeChanged();

private:
    void load();
    void scheduleSave();
    QByteArray serialize() const;
    bool moveAside();

    CalcEngine *m_calc;
    ProgrammerEngine *m_programmer;
    Converter *m_converter;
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
};
