/* WigNix: see notifications.h. */
#include "notifications.h"

#include <QDBusConnection>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QApplication>
#include <QScreen>
#include <QDebug>

static const int NOTICE_WIDTH = 340;
static const int NOTICE_GAP = 4;
static const int NOTICE_TOP = 30;      /* just under the bar */
static const int NOTICE_MS = 7000;

NotificationServer::NotificationServer(QObject *parent) : QObject(parent)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.registerService(QStringLiteral("org.freedesktop.Notifications"))) {
        qWarning() << "WigNix: another notification server owns the bus name; notices disabled";
        return;
    }
    bus.registerObject(QStringLiteral("/org/freedesktop/Notifications"), this,
                       QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals);
}

NotificationServer::Notice NotificationServer::makeNotice(uint id)
{
    Notice n;
    n.id = id;
    /* override-redirect: the window manager never sees the panel, so it
     * neither decorates it nor keeps other windows out of its way */
    n.panel = new QFrame(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::X11BypassWindowManagerHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
    n.panel->setObjectName(QStringLiteral("wignixNotice"));
    n.panel->setAttribute(Qt::WA_ShowWithoutActivating, true);
    n.panel->setAttribute(Qt::WA_StyledBackground, true);
    n.panel->setFixedWidth(NOTICE_WIDTH);
    QVBoxLayout *v = new QVBoxLayout(n.panel);
    v->setContentsMargins(8, 6, 8, 6);
    v->setSpacing(2);
    n.app = new QLabel(n.panel);
    n.app->setObjectName(QStringLiteral("noticeApp"));
    n.subject = new QLabel(n.panel);
    n.subject->setObjectName(QStringLiteral("noticeSubject"));
    n.subject->setTextFormat(Qt::PlainText);
    v->addWidget(n.app);
    v->addWidget(n.subject);
    QHBoxLayout *row = new QHBoxLayout;
    row->addStretch(1);
    QPushButton *dismiss = new QPushButton(tr("Dismiss"), n.panel);
    dismiss->setFocusPolicy(Qt::NoFocus);
    row->addWidget(dismiss);
    v->addLayout(row);
    connect(dismiss, &QPushButton::clicked, this, [this, id] { close(id, 2); });
    n.timer = new QTimer(this);
    n.timer->setSingleShot(true);
    connect(n.timer, &QTimer::timeout, this, [this, id] { close(id, 1); });
    return n;
}

uint NotificationServer::Notify(const QString &app_name, uint replaces_id, const QString &app_icon,
                                const QString &summary, const QString &body, const QStringList &actions,
                                const QVariantMap &hints, int expire_timeout)
{
    Q_UNUSED(app_icon);
    Q_UNUSED(body);
    Q_UNUSED(actions);
    Q_UNUSED(hints);
    Q_UNUSED(expire_timeout);
    int at = -1;
    for (int i = 0; i < m_notices.size(); ++i)
        if (replaces_id && m_notices[i].id == replaces_id)
            at = i;
    if (at < 0) {
        m_notices << makeNotice(m_next++);
        at = m_notices.size() - 1;
    }
    Notice &n = m_notices[at];
    const QString app = app_name.trimmed().isEmpty() ? tr("Notice") : app_name.trimmed();
    n.app->setText(app);
    /* one line each: the subject is cut to the panel width */
    QFontMetrics fm(n.subject->font());
    n.subject->setText(fm.elidedText(summary.simplified(), Qt::ElideRight, NOTICE_WIDTH - 20));
    n.timer->start(NOTICE_MS);
    n.panel->adjustSize();
    if (!n.panel->isVisible())
        n.panel->show();
    place();
    return n.id;
}

void NotificationServer::place()
{
    const QRect screen = qApp->primaryScreen()->geometry();
    int y = screen.y() + NOTICE_TOP;
    for (Notice &n : m_notices) {
        n.panel->move(screen.x() + screen.width() - n.panel->width() - NOTICE_GAP, y);
        y += n.panel->height() + NOTICE_GAP;
    }
}

void NotificationServer::close(uint id, uint reason)
{
    for (int i = 0; i < m_notices.size(); ++i) {
        if (m_notices[i].id != id)
            continue;
        Notice n = m_notices.takeAt(i);
        n.timer->stop();
        n.timer->deleteLater();
        n.panel->hide();
        n.panel->deleteLater();
        emit NotificationClosed(id, reason);
        break;
    }
    place();
}

void NotificationServer::CloseNotification(uint id)
{
    close(id, 3);
}

QStringList NotificationServer::GetCapabilities()
{
    return { QStringLiteral("body") };
}

QString NotificationServer::GetServerInformation(QString &vendor, QString &version, QString &spec_version)
{
    vendor = QStringLiteral("WigNix");
    version = QStringLiteral("1");
    spec_version = QStringLiteral("1.2");
    return QStringLiteral("wignix-menu");
}
