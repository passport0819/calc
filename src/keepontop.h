#pragma once

#include <QObject>
#include <QPointer>
#include <QStringList>

#include <functional>

class QWindow;

// "Keep on top": calc's window stays above the others. Off at every start:
// the session keeps what is calculated and in which mode, not the state of
// the window, so this is not remembered either.
//
// Hyprland has no hint for it; there calc's window is made floating and
// pinned (above the tiled windows, on every workspace) with hyprctl. X11 has
// the window flag. Other Wayland compositors offer programs no way to do it.
class KeepOnTop : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool on READ on WRITE setOn NOTIFY onChanged)
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    // Why it is not available, for the tooltip; empty when it is.
    Q_PROPERTY(QString unavailableReason READ unavailableReason NOTIFY availableChanged)

public:
    enum Backend { None, Hyprland, X11 };
    Q_ENUM(Backend)
    // Starts a program and returns at once; false when it could not start.
    using Runner = std::function<bool(const QString &program, const QStringList &arguments)>;
    // Runs a program, waits for it and returns what it printed; empty when
    // it could not run.
    using Reader = std::function<QByteArray(const QString &program, const QStringList &arguments)>;

    explicit KeepOnTop(QObject *parent = nullptr);

    // What this desktop offers; Hyprland only when hyprctl is there too.
    static Backend detect();

    bool on() const { return m_on; }
    void setOn(bool on);
    bool available() const { return m_backend != None; }
    QString unavailableReason() const;

    // Takes over the window's real state on Hyprland, where a shortcut may
    // have pinned or unpinned it since (asked when the menu opens). Changes
    // nothing when Hyprland does not answer or calc's window is not found.
    Q_INVOKABLE void refresh();

    // The window X11 marks (Hyprland finds it by calc's process id).
    void setWindow(QWindow *window);
    // For tests.
    void setBackend(Backend backend);
    void setRunner(Runner runner);
    void setReader(Reader reader);

signals:
    void onChanged();
    void availableChanged();

private:
    Backend m_backend = None;
    Runner m_runner;
    Reader m_reader;
    QPointer<QWindow> m_window;
    bool m_on = false;
};
