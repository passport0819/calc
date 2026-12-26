#pragma once

#include <utility>

#include <QColor>
#include <QList>
#include <QFileSystemWatcher>
#include <QObject>
#include <QProcess>
#include <QLocalSocket>
#include <QTimer>

// Follows the current Omarchy theme live: the colors in colors.toml, the
// control styling the Omarchy shell uses (shell.toml [controls] and [font]),
// and Hyprland's window rounding. Every value has a fallback, so the app
// looks right without Omarchy too.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool dark READ dark NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor surface READ surface NOTIFY changed)        // lighter_background: panels, popups
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QColor muted READ muted NOTIFY changed)            // secondary text
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QColor selection READ selection NOTIFY changed)
    Q_PROPERTY(QColor error READ error NOTIFY changed)            // the theme's red
    // Control chrome from shell.toml [controls]: a control is filled with
    // controlColor at the given alpha, outlined with borderColor.
    Q_PROPERTY(QColor controlColor READ controlColor NOTIFY changed)
    Q_PROPERTY(QColor borderColor READ borderColor NOTIFY changed)
    Q_PROPERTY(qreal normalFillAlpha READ normalFillAlpha NOTIFY changed)
    Q_PROPERTY(qreal normalBorderAlpha READ normalBorderAlpha NOTIFY changed)
    Q_PROPERTY(int borderWidth READ borderWidth NOTIFY changed)
    Q_PROPERTY(qreal hoverFillAlpha READ hoverFillAlpha NOTIFY changed)
    Q_PROPERTY(qreal hoverBorderAlpha READ hoverBorderAlpha NOTIFY changed)
    Q_PROPERTY(qreal pressedFillAlpha READ pressedFillAlpha NOTIFY changed)
    Q_PROPERTY(qreal selectedFillAlpha READ selectedFillAlpha NOTIFY changed)
    Q_PROPERTY(int fontSize READ fontSize NOTIFY changed)         // [font] base-size, px
    Q_PROPERTY(QString fontFamily READ fontFamily CONSTANT)       // Omarchy's monospace font
    Q_PROPERTY(int radius READ radius NOTIFY changed)             // Hyprland decoration:rounding

public:
    // hyprctl and hyprlandEvents (Hyprland's event socket) are for tests; by
    // default both are found from the running Hyprland, if there is one.
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &hyprlandEvents = {});
    ~Theme() override;

    bool dark() const { return m_dark; }
    QColor background() const { return m_background; }
    QColor surface() const { return m_surface; }
    QColor foreground() const { return m_foreground; }
    QColor muted() const { return m_muted; }
    QColor accent() const { return m_accent; }
    QColor accentForeground() const;
    QColor selection() const { return m_selection; }
    QColor error() const { return m_error; }
    QColor controlColor() const { return m_controlColor; }
    QColor borderColor() const { return m_borderColor; }
    qreal normalFillAlpha() const { return m_normalFill; }
    qreal normalBorderAlpha() const { return m_normalBorder; }
    int borderWidth() const { return m_borderWidth; }
    qreal hoverFillAlpha() const { return m_hoverFill; }
    qreal hoverBorderAlpha() const { return m_hoverBorder; }
    qreal pressedFillAlpha() const { return m_pressedFill; }
    qreal selectedFillAlpha() const { return m_selectedFill; }
    int fontSize() const { return m_fontSize; }
    QString fontFamily() const { return QStringLiteral("monospace"); }
    int radius() const { return m_radius; }

    // A flat `key = "value"` / `key = 1.0` reader for the TOML subset Omarchy
    // writes. `section` is the [table] name, empty for top-level keys.
    static QString readValue(const QString &toml, const QString &section, const QString &key);
    // Hyprland's event socket for the running instance, empty without one.
    static QString hyprlandEventSocket();
    // Reads the theme folder now; the folder watcher calls it after a theme
    // switch. Public for the UI probe, which swaps the files itself.
    void reload();

    // The WCAG contrast ratio of two colours, 1 to 21 ((lighter + 0.05) /
    // (darker + 0.05) of their relative luminance).
    static double contrast(const QColor &a, const QColor &b);
    // G216 (0.12.0): text that reaches `minimum` against every one of
    // grounds. The colour itself when it does; else moved towards `toward`
    // (or white, or black, when even that falls short) only as far as it
    // takes.
    static QColor readable(const QColor &text, const QList<QColor> &grounds, const QColor &toward,
                           bool dark, double minimum = 4.5);

signals:
    void changed();

private:
    void refreshRounding();

    QString m_directory;
    // What a theme leaves out: also after a live switch from a theme that
    // set it, as after a restart (audit R20).
    static constexpr QRgb DefaultBackground = 0x0e0e10, DefaultSurface = 0x1a1a1e, DefaultForeground = 0xffffff,
                          DefaultMuted = 0x8a8a8a, DefaultAccent = 0xffd60a, DefaultSelection = 0x333333,
                          DefaultError = 0xff6b6b, DefaultControl = 0xffffff, DefaultBorder = 0xffffff;
    static constexpr qreal DefaultNormalFill = 0.04, DefaultNormalBorder = 0.4, DefaultHoverFill = 0.08,
                           DefaultHoverBorder = 0.25, DefaultPressedFill = 0.22, DefaultSelectedFill = 0.18;
    static constexpr int DefaultBorderWidth = 1, DefaultFontSize = 12;

    bool m_dark = true;
    QColor m_background{DefaultBackground}, m_surface{DefaultSurface}, m_foreground{DefaultForeground},
        m_muted{DefaultMuted};
    // The theme's own grey; m_muted is it made readable (G216).
    QColor m_themeMuted{DefaultMuted};
    QColor m_accent{DefaultAccent}, m_selection{DefaultSelection}, m_error{DefaultError};
    QColor m_controlColor{DefaultControl}, m_borderColor{DefaultBorder};
    qreal m_normalFill = DefaultNormalFill, m_normalBorder = DefaultNormalBorder, m_hoverFill = DefaultHoverFill,
          m_hoverBorder = DefaultHoverBorder;
    qreal m_pressedFill = DefaultPressedFill, m_selectedFill = DefaultSelectedFill;
    int m_borderWidth = DefaultBorderWidth;
    int m_fontSize = DefaultFontSize;

    QFileSystemWatcher m_watcher;
    QString m_beside;                      // the folder that holds m_directory, while that is there
    std::pair<quint64, quint64> m_folder;  // which folder m_directory was at the last reload()
    QTimer m_debounce;
    QString m_hyprctl;
    int m_radius = 0;
    QProcess m_roundingProcess;
    QTimer m_roundingTimeout;
    bool m_refreshAgain = false;
    // Hyprland announces every config reload (a theme switch, the user's own
    // edits) on its event socket; the corners are asked for again only then.
    void connectEvents();
    QString m_eventsPath;
    QLocalSocket m_events;
    QByteArray m_eventBuffer;
    QTimer m_eventsRetry;
};
