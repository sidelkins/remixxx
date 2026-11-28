// [AI-generated text: the comments in this file were written by Claude Code.]

#include "widget/wnotification.h"

#include <QEvent>
#include <QTimer>

#include "moc_wnotification.cpp"

namespace {

constexpr int kShowMs = 6000;
constexpr int kMarginPx = 16;

} // anonymous namespace

QPointer<WNotification> WNotification::s_pInstance;

WNotification::WNotification(QWidget* pWindow)
        : QLabel(pWindow),
          m_pHideTimer(new QTimer(this)) {
    setObjectName(QStringLiteral("WNotification"));
    setFocusPolicy(Qt::NoFocus);
    setWordWrap(true);
    setMaximumWidth(420);
    setMargin(10);
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    m_pHideTimer->setSingleShot(true);
    connect(m_pHideTimer, &QTimer::timeout, this, &QWidget::hide);
    // Follow the window when it is resized.
    pWindow->installEventFilter(this);
}

void WNotification::notify(QWidget* pWindow, const QString& text, Kind kind) {
    if (!pWindow) {
        return;
    }
    pWindow = pWindow->window();
    if (!s_pInstance || s_pInstance->parentWidget() != pWindow) {
        delete s_pInstance;
        s_pInstance = new WNotification(pWindow);
    }
    s_pInstance->showText(text, kind);
}

void WNotification::showText(const QString& text, Kind kind) {
    // Styled here: skins don't know this widget. Readable on dark and light
    // skins alike.
    const QString border = kind == Kind::Error ? QStringLiteral("#e05050")
                                               : QStringLiteral("#56b4e9");
    setStyleSheet(QStringLiteral(
            "QLabel#WNotification { background-color: rgba(20, 20, 20, 230);"
            " color: #f0f0f0; border: 2px solid %1; border-radius: 6px; }")
                    .arg(border));
    setText(text);
    adjustSize();
    reposition();
    QLabel::show();
    raise();
    m_pHideTimer->start(kShowMs);
}

void WNotification::reposition() {
    const QWidget* pWindow = parentWidget();
    if (!pWindow) {
        return;
    }
    move(pWindow->width() - width() - kMarginPx, pWindow->height() - height() - kMarginPx);
}

bool WNotification::eventFilter(QObject* pObject, QEvent* pEvent) {
    if (pObject == parentWidget() && pEvent->type() == QEvent::Resize) {
        reposition();
    }
    return QLabel::eventFilter(pObject, pEvent);
}

void WNotification::mousePressEvent(QMouseEvent* pEvent) {
    // Click to dismiss.
    Q_UNUSED(pEvent);
    hide();
}

// [End of AI-generated text.]
