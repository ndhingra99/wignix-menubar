/* WigNix: the TZ button at the right end of the bar. Its menu searches the
 * zoneinfo database by name or UTC offset, shows the current time in the
 * four zones used most recently, and switches /etc/localtime through the
 * wignix-netconf helper. */
#pragma once

#include <QToolButton>
#include <QMenu>
#include <QLineEdit>
#include <QTimer>
#include <QStringList>
#include <QList>

class TimezoneMenu : public QToolButton
{
    Q_OBJECT
public:
    explicit TimezoneMenu(QWidget *parent = nullptr);

private:
    QMenu *m_menu;
    QLineEdit *m_search;
    QTimer *m_clock;
    QStringList m_zones;
    QList<QAction *> m_entries;
    QString current() const;
    QStringList recent() const;
    void remember(const QString &zone);
    QString describe(const QString &zone) const;
    QStringList matches(const QString &query) const;
    void rebuild();
    void choose(const QString &zone);
};
