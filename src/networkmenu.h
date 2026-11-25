/* WigNix: one button per network interface in the bar's top-right corner.
 * Wireless interfaces list the networks wpa_supplicant can see and connect
 * to them, or join a hidden network by name; a radio turned off by its
 * hardware switch shows as off and is not scanned. Every interface can switch
 * between DHCP and a static address with its own DNS servers, applied
 * through dhcpcd. wpa_supplicant is driven over its control socket, so
 * passphrases never appear in a process's arguments. */
#pragma once

#include <QWidget>
#include <QToolButton>
#include <QMenu>
#include <QTimer>
#include <QHash>
#include <QString>
#include <QStringList>

class NetworkMenus : public QWidget
{
    Q_OBJECT
public:
    explicit NetworkMenus(QWidget *parent = nullptr);

private slots:
    void refresh();

private:
    struct Iface {
        QToolButton *button;
        QMenu *menu;
        bool wireless;
        /* wireless scanning while the menu is open */
        QTimer *scanTimer;
        QAction *scanning;
        QAction *anchor;
        QList<QAction *> nets;
        QString current;
        int spin;
        int ticks;
        qint64 lastScan;
    };
    QHash<QString, QString> m_wifiNames, m_etherNames;
    QHash<QString, Iface> m_ifaces;
    QTimer *m_timer;

    QStringList interfaces() const;
    bool isWireless(const QString &iface) const;
    bool radioSwitchedOff(const QString &iface) const;
    static QByteArray ssidBytes(const QString &encoded);
    QString address(const QString &iface) const;
    QString operstate(const QString &iface) const;
    QString wpa(const QString &iface, const QStringList &args, bool *ok = nullptr) const;
    void buildMenu(const QString &iface);
    void scanTick(const QString &iface);
    void showScanResults(const QString &iface);
    void connectWifi(const QString &iface, const QString &encoded, bool secured);
    void joinHidden(const QString &iface);
    bool finishNetwork(const QString &iface, const QString &id, const QStringList &settings);
    QString askPassphrase(const QString &ssid, bool *ok);
    void configureAddress(const QString &iface);
    bool privileged(const QStringList &args, QString *error);
};
