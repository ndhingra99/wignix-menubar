/* WigNix: see networkmenu.h. */
#include "networkmenu.h"

#include <QHBoxLayout>
#include <QProcess>
#include <QDir>
#include <QFile>
#include <QDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QRadioButton>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QMessageBox>
#include <QLabel>
#include <QRegularExpression>
#include <QDateTime>
#include <QVBoxLayout>
#include <QPushButton>
#include <QEvent>
#include <QApplication>
#include <QComboBox>
#include <QFileInfo>
#include <algorithm>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static const char *HELPER = "/usr/lib/wignix-menu/wignix-netconf";
static const int MAX_NETWORKS = 28;

NetworkMenus::NetworkMenus(QWidget *parent) : QWidget(parent), m_timer(new QTimer(this))
{
    QHBoxLayout *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 4, 0);
    layout->setSpacing(2);
    connect(m_timer, &QTimer::timeout, this, &NetworkMenus::refresh);
    m_timer->start(10000);
    refresh();
}

/* Only the machine's own network hardware: an interface backed by a device
 * (built in or USB). Bridges, VM taps, VPN tunnels and loopback have none. */
QStringList NetworkMenus::interfaces() const
{
    QStringList out;
    const QStringList all = QDir(QStringLiteral("/sys/class/net")).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : all)
        if (QFileInfo::exists(QStringLiteral("/sys/class/net/") + name + QStringLiteral("/device")))
            out << name;
    return out;
}

bool NetworkMenus::isWireless(const QString &iface) const
{
    return QDir(QStringLiteral("/sys/class/net/") + iface + QStringLiteral("/wireless")).exists();
}

QString NetworkMenus::operstate(const QString &iface) const
{
    QFile f(QStringLiteral("/sys/class/net/") + iface + QStringLiteral("/operstate"));
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromLatin1(f.readAll()).trimmed();
}

QString NetworkMenus::address(const QString &iface) const
{
    QProcess p;
    p.start(QStringLiteral("ip"), { QStringLiteral("-o"), QStringLiteral("-4"), QStringLiteral("addr"), QStringLiteral("show"), QStringLiteral("dev"), iface });
    p.waitForFinished(2000);
    const QString out = QString::fromLocal8Bit(p.readAllStandardOutput());
    QRegularExpression re(QStringLiteral("inet (\\S+)"));
    QRegularExpressionMatch m = re.match(out);
    return m.hasMatch() ? m.captured(1) : QString();
}

/* One request on wpa_supplicant's control socket for the interface, the way
 * wpa_cli talks to it: a datagram socket bound to a path of our own, the
 * command (the arguments joined by spaces) out, one reply back. Nothing
 * passes through another process, so passphrases stay out of every
 * process's arguments. */
QString NetworkMenus::wpa(const QString &iface, const QStringList &args, bool *ok) const
{
    static int serial = 0;
    if (ok)
        *ok = false;
    const QByteArray server = QByteArrayLiteral("/run/wpa_supplicant/") + iface.toLocal8Bit();
    const QByteArray local = QStringLiteral("/tmp/wignix-menu-%1-%2").arg(::getpid()).arg(++serial).toLocal8Bit();
    struct sockaddr_un sa, la;
    if (server.size() >= (int)sizeof(sa.sun_path) || local.size() >= (int)sizeof(la.sun_path))
        return QString();
    memset(&sa, 0, sizeof(sa));
    memset(&la, 0, sizeof(la));
    sa.sun_family = la.sun_family = AF_UNIX;
    memcpy(sa.sun_path, server.constData(), server.size());
    memcpy(la.sun_path, local.constData(), local.size());

    const int fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return QString();
    ::unlink(local.constData());
    QString out;
    if (::bind(fd, (struct sockaddr *)&la, sizeof(la)) == 0
        && ::connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0) {
        /* command names are upper case on the socket (wpa_cli upper-cases them) */
        QStringList words = args;
        if (!words.isEmpty())
            words[0] = words.at(0).toUpper();
        const QByteArray cmd = words.join(QLatin1Char(' ')).toUtf8();
        if (::send(fd, cmd.constData(), cmd.size(), 0) == cmd.size()) {
            static char buf[65536];
            struct pollfd pfd = { fd, POLLIN, 0 };
            /* skip event messages ("<3>..."), which come only to attached clients */
            while (::poll(&pfd, 1, 5000) > 0) {
                const ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
                if (n < 0)
                    break;
                if (n > 0 && buf[0] == '<')
                    continue;
                out = QString::fromUtf8(buf, (int)n).trimmed();
                if (ok)
                    *ok = !out.isEmpty() && !out.startsWith(QLatin1String("FAIL"))
                          && !out.startsWith(QLatin1String("UNKNOWN COMMAND"));
                break;
            }
        }
    }
    ::close(fd);
    ::unlink(local.constData());
    return out;
}

/* A switch on the machine (or on the card) that cuts the radio: the card's
 * own rfkill entry, or a platform-wide Wi-Fi one, reporting a hard block. */
bool NetworkMenus::radioSwitchedOff(const QString &iface) const
{
    const QString phy = QFileInfo(QStringLiteral("/sys/class/net/") + iface + QStringLiteral("/phy80211")).canonicalFilePath();
    const QString phyName = QFileInfo(phy).fileName();
    const QDir rfkill(QStringLiteral("/sys/class/rfkill"));
    const QStringList entries = rfkill.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System);
    auto read = [&](const QString &entry, const char *file) {
        QFile f(rfkill.filePath(entry) + QLatin1Char('/') + QLatin1String(file));
        return f.open(QIODevice::ReadOnly) ? QString::fromLatin1(f.readAll()).trimmed() : QString();
    };
    for (const QString &e : entries) {
        if (read(e, "hard") != QLatin1String("1"))
            continue;
        const QString name = read(e, "name");
        if (!phyName.isEmpty() && name == phyName)
            return true;
        if (read(e, "type") == QLatin1String("wlan") && !name.startsWith(QLatin1String("phy")))
            return true;
    }
    return false;
}

/* wpa_supplicant shows SSIDs with C-style escapes (\" \\ \xNN, ...);
 * these are the SSID's own bytes. */
QByteArray NetworkMenus::ssidBytes(const QString &encoded)
{
    const QByteArray in = encoded.toUtf8();
    QByteArray out;
    for (int i = 0; i < in.size(); ++i) {
        char c = in.at(i);
        if (c != '\\' || i + 1 >= in.size()) {
            out += c;
            continue;
        }
        c = in.at(++i);
        switch (c) {
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'e': out += '\033'; break;
        case 'x':
            if (i + 2 < in.size()) {
                bool hexOk = false;
                const int v = in.mid(i + 1, 2).toInt(&hexOk, 16);
                if (hexOk) {
                    out += char(v);
                    i += 2;
                    break;
                }
            }
            out += 'x';
            break;
        default: out += c; break; /* \" and \\ */
        }
    }
    return out;
}

void NetworkMenus::refresh()
{
    const QStringList names = interfaces();
    int nw = 0, ne = 0;
    for (const QString &name : names) {
        if (isWireless(name)) {
            nw++;
            m_wifiNames.insert(name, nw == 1 ? QStringLiteral("WiFi") : QStringLiteral("WiFi %1").arg(nw));
        } else {
            ne++;
            m_etherNames.insert(name, QStringLiteral("Ether%1").arg(ne));
        }
    }
    for (const QString &name : names) {
        if (!m_ifaces.contains(name)) {
            Iface i;
            i.wireless = isWireless(name);
            i.button = new QToolButton(this);
            i.button->setPopupMode(QToolButton::InstantPopup);
            i.button->setAutoRaise(true);
            i.button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            i.menu = new QMenu(i.button);
            i.button->setMenu(i.menu);
            i.scanTimer = new QTimer(this);
            i.scanning = nullptr;
            i.anchor = nullptr;
            i.spin = 0;
            i.ticks = 0;
            i.lastScan = 0;
            connect(i.scanTimer, &QTimer::timeout, this, [this, name] { scanTick(name); });
            connect(i.menu, &QMenu::aboutToShow, this, [this, name] { buildMenu(name); });
            connect(i.menu, &QMenu::aboutToHide, this, [this, name] {
                if (!m_ifaces.contains(name))
                    return;
                m_ifaces[name].scanTimer->stop();
                /* the button would otherwise keep its hover look until the pointer returns */
                QToolButton *b = m_ifaces[name].button;
                b->setAttribute(Qt::WA_UnderMouse, false);
                QEvent leave(QEvent::Leave);
                QApplication::sendEvent(b, &leave);
                b->update();
            });
            layout()->addWidget(i.button);
            m_ifaces.insert(name, i);
        }
        Iface &i = m_ifaces[name];
        const QString addr = address(name);
        QString label = name;
        if (i.wireless) {
            const QString status = wpa(name, { QStringLiteral("status") });
            QRegularExpression re(QStringLiteral("^ssid=(.*)$"), QRegularExpression::MultilineOption);
            QRegularExpressionMatch m = re.match(status);
            const QString ssid = QString::fromUtf8(ssidBytes(m.captured(1)));
            if (m.hasMatch() && !addr.isEmpty())
                label = ssid;
            else if (m.hasMatch())
                label = ssid + QStringLiteral(" …");
        }
        /* WiFi / Ether1, Ether2 ... rather than kernel names; the menu shows the name */
        QString kind;
        if (i.wireless)
            kind = m_wifiNames.value(name, QStringLiteral("WiFi"));
        else
            kind = m_etherNames.value(name, QStringLiteral("Ether"));
        if (i.wireless && radioSwitchedOff(name)) {
            i.button->setText(kind + QStringLiteral(" off"));
            i.button->setToolTip(name + QStringLiteral(": radio turned off by its hardware switch"));
            continue;
        }
        i.button->setText(addr.isEmpty() ? kind + QStringLiteral(" ✕") : kind);
        i.button->setToolTip(name + (addr.isEmpty() ? QStringLiteral(": no address") : QStringLiteral(": ") + addr)
                             + (i.wireless && label != name ? QStringLiteral(", ") + label : QString()));
    }
    const QList<QString> known = m_ifaces.keys();
    for (const QString &name : known) {
        if (!names.contains(name)) {
            delete m_ifaces[name].button;
            m_ifaces.remove(name);
        }
    }
}

void NetworkMenus::buildMenu(const QString &iface)
{
    Iface &i = m_ifaces[iface];
    QMenu *menu = i.menu;
    menu->clear();
    const QString addr = address(iface);
    QAction *title = menu->addAction(iface + QStringLiteral("  ") + (addr.isEmpty() ? tr("no address") : addr)
                                     + QStringLiteral("  (") + operstate(iface) + QStringLiteral(")"));
    title->setEnabled(false);
    menu->addSeparator();

    if (i.wireless && radioSwitchedOff(iface)) {
        /* no scan, no network list: the radio cannot transmit */
        i.nets.clear();
        i.scanning = nullptr;
        i.anchor = nullptr;
        i.scanTimer->stop();
        QAction *off = menu->addAction(tr("Wi-Fi is off: turn on the hardware switch"));
        off->setEnabled(false);
        menu->addSeparator();
    } else if (i.wireless) {
        const QString status = wpa(iface, { QStringLiteral("status") });
        QRegularExpression ssidRe(QStringLiteral("^ssid=(.*)$"), QRegularExpression::MultilineOption);
        /* wpa_supplicant's escaped form, as list_networks and scan_results show it */
        i.current = ssidRe.match(status).captured(1);
        /* the list fills in while the scan runs; the spinner shows it is running */
        i.nets.clear();
        i.spin = 0;
        i.ticks = 0;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if (now - i.lastScan >= 60) {
            /* one scan per opening, and not more than once a minute; the list
             * is filled in once, when the results are in */
            i.lastScan = now;
            i.scanning = menu->addAction(QStringLiteral("SCANNING |"));
            i.scanning->setEnabled(false);
            i.anchor = menu->addSeparator();
            wpa(iface, { QStringLiteral("scan") });
            i.scanTimer->start(200);
        } else {
            i.scanning = menu->addAction(tr("Networks"));
            i.scanning->setEnabled(false);
            i.anchor = menu->addSeparator();
            showScanResults(iface);
        }
        QAction *hidden = menu->addAction(tr("Hidden network…"));
        connect(hidden, &QAction::triggered, this, [this, iface] { joinHidden(iface); });
        if (!i.current.isEmpty()) {
            QAction *d = menu->addAction(tr("Disconnect from %1").arg(QString::fromUtf8(ssidBytes(i.current))));
            connect(d, &QAction::triggered, this, [this, iface] { wpa(iface, { QStringLiteral("disconnect") }); refresh(); });
        } else {
            QAction *r = menu->addAction(tr("Reconnect"));
            connect(r, &QAction::triggered, this, [this, iface] { wpa(iface, { QStringLiteral("reconnect") }); refresh(); });
        }
        QAction *rs = menu->addAction(tr("Restart wpa_supplicant"));
        connect(rs, &QAction::triggered, this, [this] { QString e; if (!privileged({ QStringLiteral("restart"), QStringLiteral("wpa_supplicant") }, &e)) QMessageBox::warning(nullptr, tr("Network"), e); });
        menu->addSeparator();
    }
    QAction *cfg = menu->addAction(tr("Address and DNS…"));
    connect(cfg, &QAction::triggered, this, [this, iface] { configureAddress(iface); });
    QAction *rd = menu->addAction(tr("Restart dhcpcd"));
    connect(rd, &QAction::triggered, this, [this] { QString e; if (!privileged({ QStringLiteral("restart"), QStringLiteral("dhcpcd") }, &e)) QMessageBox::warning(nullptr, tr("Network"), e); });
}

void NetworkMenus::scanTick(const QString &iface)
{
    if (!m_ifaces.contains(iface))
        return;
    Iface &i = m_ifaces[iface];
    if (!i.scanning)
        return;
    static const char spinner[] = "|/-\\";
    i.spin = (i.spin + 1) % 4;
    i.ticks++;
    /* wait for the scan to finish (wpa_supplicant reports it in its status),
     * at most eight seconds, then fill the list in one go */
    bool done = i.ticks >= 40;
    if (!done && i.ticks % 5 == 0)
        done = !wpa(iface, { QStringLiteral("status") }).contains(QLatin1String("wpa_state=SCANNING"))
               && i.ticks >= 10;
    if (done) {
        i.scanTimer->stop();
        i.scanning->setText(tr("Networks"));
        showScanResults(iface);
        return;
    }
    i.scanning->setText(QStringLiteral("SCANNING ") + QLatin1Char(spinner[i.spin]));
}

void NetworkMenus::showScanResults(const QString &iface)
{
    Iface &i = m_ifaces[iface];
    const QString results = wpa(iface, { QStringLiteral("scan_results") });
    /* bssid / frequency / signal level / flags / ssid */
    QStringList seen;
    QList<QAction *> fresh;
    /* strongest first, and only the strongest 28 so the menu stays one column */
    QList<QStringList> rows;
    const QStringList lines = results.split(QLatin1Char('\n'));
    for (int n = 1; n < lines.size(); ++n) {
        const QStringList cols = lines.at(n).split(QLatin1Char('\t'));
        if (cols.size() >= 5 && !cols.at(4).trimmed().isEmpty())
            rows << cols;
    }
    std::sort(rows.begin(), rows.end(), [](const QStringList &a, const QStringList &b) { return a.at(2).toInt() > b.at(2).toInt(); });
    for (const QStringList &cols : rows) {
        if (fresh.size() >= MAX_NETWORKS)
            break;
        const QString ssid = cols.at(4).trimmed();
        if (seen.contains(ssid))
            continue;
        seen << ssid;
        const int level = cols.at(2).toInt();
        int pct = level >= -50 ? 100 : (level <= -100 ? 0 : 2 * (level + 100));
        const bool secured = cols.at(3).contains(QLatin1String("WPA")) || cols.at(3).contains(QLatin1String("WEP"));
        QAction *a = new QAction(QStringLiteral("%1   %2%%3").arg(QString::fromUtf8(ssidBytes(ssid)).replace(QLatin1Char('&'), QStringLiteral("&&")))
                                 .arg(pct).arg(secured ? QStringLiteral("  🔒") : QString()), i.menu);
        a->setCheckable(true);
        a->setChecked(ssid == i.current);
        connect(a, &QAction::triggered, this, [this, iface, ssid, secured] { connectWifi(iface, ssid, secured); });
        fresh << a;
    }
    if (fresh.isEmpty()) {
        QAction *none = new QAction(tr("no networks found"), i.menu);
        none->setEnabled(false);
        fresh << none;
    }
    for (QAction *old : i.nets) {
        i.menu->removeAction(old);
        old->deleteLater();
    }
    i.nets = fresh;
    for (QAction *a : fresh)
        i.menu->insertAction(i.anchor, a);
}

/* `encoded` is the SSID as wpa_supplicant lists it (escaped); it is set as
 * hex, so quotes or any other byte in it reach wpa_supplicant intact. */
void NetworkMenus::connectWifi(const QString &iface, const QString &encoded, bool secured)
{
    bool ok = false;
    const QString display = QString::fromUtf8(ssidBytes(encoded));
    const QString list = wpa(iface, { QStringLiteral("LIST_NETWORKS") }, &ok);
    QString id;
    const QStringList lines = list.split(QLatin1Char('\n'));
    for (int n = 1; n < lines.size(); ++n) {
        const QStringList cols = lines.at(n).split(QLatin1Char('\t'));
        if (cols.size() >= 2 && cols.at(1) == encoded) {
            id = cols.at(0);
            break;
        }
    }
    if (id.isEmpty()) {
        QStringList settings{ QStringLiteral("ssid ") + QString::fromLatin1(ssidBytes(encoded).toHex()) };
        if (secured) {
            const QString psk = askPassphrase(display, &ok);
            if (!ok || psk.isEmpty())
                return;
            settings << QStringLiteral("psk \"") + psk + QLatin1Char('"');
        } else {
            settings << QStringLiteral("key_mgmt NONE");
        }
        id = wpa(iface, { QStringLiteral("ADD_NETWORK") }, &ok);
        if (!ok || id.isEmpty()) {
            QMessageBox::warning(nullptr, tr("Network"), tr("wpa_supplicant refused a new network on %1.").arg(iface));
            return;
        }
        if (!finishNetwork(iface, id, settings))
            return;
    }
    wpa(iface, { QStringLiteral("ENABLE_NETWORK"), id });
    wpa(iface, { QStringLiteral("SELECT_NETWORK"), id });
    wpa(iface, { QStringLiteral("SAVE_CONFIG") });
    QTimer::singleShot(4000, this, &NetworkMenus::refresh);
}

/* Applies "field value" settings to a network just added; on the first
 * one wpa_supplicant rejects, the network is removed again and the field
 * named. */
bool NetworkMenus::finishNetwork(const QString &iface, const QString &id, const QStringList &settings)
{
    for (const QString &s : settings) {
        bool ok = false;
        wpa(iface, { QStringLiteral("SET_NETWORK"), id, s }, &ok);
        if (!ok) {
            wpa(iface, { QStringLiteral("REMOVE_NETWORK"), id });
            const QString field = s.section(QLatin1Char(' '), 0, 0);
            QMessageBox::warning(nullptr, tr("Network"),
                                 field == QLatin1String("psk") || field == QLatin1String("sae_password")
                                     ? tr("wpa_supplicant did not accept the passphrase. A WPA2 passphrase is 8 to 63 characters, with no control characters.")
                                     : tr("wpa_supplicant did not accept the setting \"%1\" on %2.").arg(field, iface));
            return false;
        }
    }
    return true;
}

/* A network that does not announce its name: name, security and passphrase
 * typed in, scanned for directly (scan_ssid) and saved like any other. */
void NetworkMenus::joinHidden(const QString &iface)
{
    QDialog dlg;
    dlg.setWindowTitle(tr("Hidden network on %1").arg(iface));
    QFormLayout *form = new QFormLayout(&dlg);
    QLineEdit *name = new QLineEdit(&dlg);
    name->setMinimumWidth(320);
    QComboBox *security = new QComboBox(&dlg);
    security->addItem(tr("WPA2 Personal"), QStringLiteral("wpa2"));
    security->addItem(tr("WPA3 Personal"), QStringLiteral("wpa3"));
    security->addItem(tr("WPA2/WPA3 Personal"), QStringLiteral("wpa2wpa3"));
    security->addItem(tr("None (open)"), QStringLiteral("open"));
    QLineEdit *pass = new QLineEdit(&dlg);
    pass->setEchoMode(QLineEdit::Password);
    form->addRow(tr("Network name"), name);
    form->addRow(tr("Security"), security);
    form->addRow(tr("Passphrase"), pass);
    QHBoxLayout *row = new QHBoxLayout;
    QPushButton *cancel = new QPushButton(tr("Cancel"), &dlg);
    QPushButton *join = new QPushButton(tr("Join"), &dlg);
    join->setDefault(true);
    row->addWidget(cancel, 0, Qt::AlignLeft);
    row->addStretch(1);
    row->addWidget(join, 0, Qt::AlignRight);
    form->addRow(row);
    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(join, &QPushButton::clicked, &dlg, &QDialog::accept);
    auto update = [&] { pass->setEnabled(security->currentData().toString() != QLatin1String("open")); };
    update();
    connect(security, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, update);
    name->setFocus();

    QString kind;
    QByteArray ssid;
    QString psk;
    for (;;) {
        if (dlg.exec() != QDialog::Accepted)
            return;
        kind = security->currentData().toString();
        ssid = name->text().toUtf8();
        psk = pass->text();
        QString problem;
        if (ssid.isEmpty() || ssid.size() > 32)
            problem = tr("A network name is 1 to 32 bytes long.");
        else if (kind != QLatin1String("open") && psk.isEmpty())
            problem = tr("This network needs a passphrase.");
        else if ((kind == QLatin1String("wpa2") || kind == QLatin1String("wpa2wpa3"))
                 && (psk.size() < 8 || psk.size() > 63))
            problem = tr("A WPA2 passphrase is 8 to 63 characters long.");
        if (problem.isEmpty())
            break;
        QMessageBox::warning(&dlg, tr("Network"), problem);
    }

    QStringList settings{ QStringLiteral("ssid ") + QString::fromLatin1(ssid.toHex()), QStringLiteral("scan_ssid 1") };
    const QString quoted = QLatin1Char('"') + psk + QLatin1Char('"');
    if (kind == QLatin1String("open")) {
        settings << QStringLiteral("key_mgmt NONE");
    } else if (kind == QLatin1String("wpa2")) {
        settings << QStringLiteral("key_mgmt WPA-PSK") << QStringLiteral("psk ") + quoted;
    } else if (kind == QLatin1String("wpa3")) {
        /* WPA3 Personal needs protected management frames */
        settings << QStringLiteral("key_mgmt SAE") << QStringLiteral("ieee80211w 2")
                 << QStringLiteral("sae_password ") + quoted;
    } else {
        settings << QStringLiteral("key_mgmt WPA-PSK SAE") << QStringLiteral("ieee80211w 1")
                 << QStringLiteral("psk ") + quoted << QStringLiteral("sae_password ") + quoted;
    }

    bool ok = false;
    const QString id = wpa(iface, { QStringLiteral("ADD_NETWORK") }, &ok);
    if (!ok || id.isEmpty()) {
        QMessageBox::warning(nullptr, tr("Network"), tr("wpa_supplicant refused a new network on %1.").arg(iface));
        return;
    }
    if (!finishNetwork(iface, id, settings))
        return;
    wpa(iface, { QStringLiteral("ENABLE_NETWORK"), id });
    wpa(iface, { QStringLiteral("SELECT_NETWORK"), id });
    wpa(iface, { QStringLiteral("SAVE_CONFIG") });
    QTimer::singleShot(4000, this, &NetworkMenus::refresh);
}

/* Passphrase prompt with Cancel at the left end and OK at the right. */
QString NetworkMenus::askPassphrase(const QString &ssid, bool *ok)
{
    QDialog dlg;
    dlg.setWindowTitle(tr("Join %1").arg(ssid));
    QVBoxLayout *v = new QVBoxLayout(&dlg);
    v->addWidget(new QLabel(tr("Passphrase for %1:").arg(ssid), &dlg));
    QLineEdit *edit = new QLineEdit(&dlg);
    edit->setEchoMode(QLineEdit::Password);
    edit->setMinimumWidth(320);
    v->addWidget(edit);
    QHBoxLayout *row = new QHBoxLayout;
    QPushButton *cancel = new QPushButton(tr("Cancel"), &dlg);
    QPushButton *join = new QPushButton(tr("OK"), &dlg);
    join->setDefault(true);
    row->addWidget(cancel, 0, Qt::AlignLeft);
    row->addStretch(1);
    row->addWidget(join, 0, Qt::AlignRight);
    v->addLayout(row);
    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(join, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(edit, &QLineEdit::returnPressed, &dlg, &QDialog::accept);
    edit->setFocus();
    *ok = dlg.exec() == QDialog::Accepted;
    return edit->text();
}

bool NetworkMenus::privileged(const QStringList &args, QString *error)
{
    QProcess p;
    p.start(QStringLiteral("sudo"), QStringList{ QStringLiteral("-n"), QString::fromLatin1(HELPER) } + args);
    p.waitForFinished(30000);
    if (p.exitCode() == 0)
        return true;
    /* no password-free sudo: ask for the user's password once for this command */
    bool ok = false;
    const QString pw = QInputDialog::getText(nullptr, tr("Network"), tr("Your password, to change the network setup:"), QLineEdit::Password, QString(), &ok);
    if (!ok)
        return false;
    QProcess q;
    q.start(QStringLiteral("sudo"), QStringList{ QStringLiteral("-S"), QStringLiteral("-p"), QString(), QString::fromLatin1(HELPER) } + args);
    q.write((pw + QLatin1Char('\n')).toLocal8Bit());
    q.closeWriteChannel();
    q.waitForFinished(30000);
    if (q.exitCode() == 0)
        return true;
    if (error)
        *error = QString::fromLocal8Bit(q.readAllStandardError()).trimmed();
    return false;
}

void NetworkMenus::configureAddress(const QString &iface)
{
    QDialog dlg;
    dlg.setWindowTitle(tr("%1: address and DNS").arg(iface));
    QFormLayout *form = new QFormLayout(&dlg);
    QRadioButton *dhcp = new QRadioButton(tr("Automatic (DHCP)"), &dlg);
    QRadioButton *fixed = new QRadioButton(tr("Static address"), &dlg);
    QLineEdit *addr = new QLineEdit(&dlg);
    addr->setPlaceholderText(QStringLiteral("192.168.1.50/24"));
    QLineEdit *gw = new QLineEdit(&dlg);
    gw->setPlaceholderText(tr("optional"));
    QLineEdit *dns = new QLineEdit(&dlg);
    dns->setPlaceholderText(tr("optional"));
    form->addRow(dhcp);
    form->addRow(fixed);
    form->addRow(tr("Address/prefix"), addr);
    form->addRow(tr("Gateway"), gw);
    form->addRow(tr("DNS servers"), dns);
    QLabel *note = new QLabel(tr("A static address without a gateway reaches only its own network, and the\n"
                                 "machine keeps its internet route and DNS from its other links.\n"
                                 "DNS servers also apply with DHCP; leave empty to use the ones DHCP offers."), &dlg);
    form->addRow(note);
    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    /* current setting from dhcpcd.conf */
    QFile conf(QStringLiteral("/etc/dhcpcd.conf"));
    bool isStatic = false;
    if (conf.open(QIODevice::ReadOnly)) {
        const QStringList lines = QString::fromLocal8Bit(conf.readAll()).split(QLatin1Char('\n'));
        bool inBlock = false;
        for (const QString &l : lines) {
            const QString t = l.trimmed();
            if (t.startsWith(QLatin1String("interface ")))
                inBlock = (t.mid(10).trimmed() == iface);
            else if (inBlock && t.startsWith(QLatin1String("static ip_address="))) {
                isStatic = true;
                addr->setText(t.mid(18));
            } else if (inBlock && t.startsWith(QLatin1String("static routers=")))
                gw->setText(t.mid(15));
            else if (inBlock && t.startsWith(QLatin1String("static domain_name_servers=")))
                dns->setText(t.mid(27));
        }
    }
    (isStatic ? fixed : dhcp)->setChecked(true);
    auto enable = [&] { bool s = fixed->isChecked(); addr->setEnabled(s); gw->setEnabled(s); };
    enable();
    connect(dhcp, &QRadioButton::toggled, &dlg, enable);
    if (dlg.exec() != QDialog::Accepted)
        return;
    QStringList args;
    if (fixed->isChecked()) {
        static const QRegularExpression ipv4(QStringLiteral("^((25[0-5]|2[0-4]\\d|1?\\d?\\d)\\.){3}(25[0-5]|2[0-4]\\d|1?\\d?\\d)$"));
        const QString a = addr->text().trimmed(), g = gw->text().trimmed();
        const int slash = a.indexOf(QLatin1Char('/'));
        bool okPrefix = false;
        const int prefix = slash < 0 ? -1 : a.mid(slash + 1).toInt(&okPrefix);
        if (slash < 0 || !ipv4.match(a.left(slash)).hasMatch() || !okPrefix || prefix < 1 || prefix > 32) {
            QMessageBox::warning(nullptr, tr("Network"), tr("A static address needs an address and prefix, like 192.168.1.50/24."));
            return;
        }
        if (!g.isEmpty() && !ipv4.match(g).hasMatch()) {
            QMessageBox::warning(nullptr, tr("Network"), tr("The gateway is an address like 192.168.1.1, or empty."));
            return;
        }
        args << QStringLiteral("static") << iface << addr->text().trimmed() << gw->text().trimmed();
    } else {
        args << QStringLiteral("dhcp") << iface;
    }
    args << dns->text().trimmed().split(QRegularExpression(QStringLiteral("[ ,]+")), Qt::SkipEmptyParts);
    QString err;
    if (!privileged(args, &err))
        QMessageBox::warning(nullptr, tr("Network"), err.isEmpty() ? tr("The change was not applied.") : err);
    QTimer::singleShot(4000, this, &NetworkMenus::refresh);
}
