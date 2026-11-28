// [AI-generated text: the comments in this file were written by Claude Code.]

#pragma once

#include <QLabel>
#include <QPointer>

class QTimer;

/// A short, non-blocking message in the bottom right corner of a window that
/// hides itself after a few seconds. It never takes the keyboard focus, so it
/// is safe to show while performing. A new message replaces the current one.
class WNotification : public QLabel {
    Q_OBJECT
  public:
    enum class Kind {
        Info,
        Error,
    };

    /// Show `text` in `pWindow` (a top-level window).
    static void notify(QWidget* pWindow, const QString& text, Kind kind = Kind::Info);

  protected:
    bool eventFilter(QObject* pObject, QEvent* pEvent) override;
    void mousePressEvent(QMouseEvent* pEvent) override;

  private:
    explicit WNotification(QWidget* pWindow);
    void showText(const QString& text, Kind kind);
    void reposition();

    QTimer* m_pHideTimer;
    static QPointer<WNotification> s_pInstance;
};

// [End of AI-generated text.]
