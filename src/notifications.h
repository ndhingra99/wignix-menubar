/* WigNix: the bar is the session's notification server. Each notice is a
 * small panel under the top-right corner of the bar with three lines: the
 * application, the subject, and a Dismiss button. No icons or body text.
 * Notices stack downwards and go away by themselves after seven seconds. */
#pragma once

#include <QObject>
#include <QFrame>
#include <QLabel>
#include <QTimer>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

class NotificationServer : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")
public:
    explicit NotificationServer(QObject *parent = nullptr);

public slots:
    uint Notify(const QString &app_name, uint replaces_id, const QString &app_icon,
                const QString &summary, const QString &body, const QStringList &actions,
                const QVariantMap &hints, int expire_timeout);
    void CloseNotification(uint id);
    QStringList GetCapabilities();
    QString GetServerInformation(QString &vendor, QString &version, QString &spec_version);

signals:
    void NotificationClosed(uint id, uint reason);
    void ActionInvoked(uint id, const QString &action_key);

private:
    struct Notice {
        uint id;
        QFrame *panel;
        QLabel *app;
        QLabel *subject;
        QTimer *timer;
    };
    QList<Notice> m_notices;
    uint m_next = 1;
    Notice makeNotice(uint id);
    void place();
    void close(uint id, uint reason);
};
