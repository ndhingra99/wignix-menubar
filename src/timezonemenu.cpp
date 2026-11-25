/* WigNix: see timezonemenu.h. */
#include "timezonemenu.h"

#include <QWidgetAction>
#include <QTimeZone>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QProcess>
#include <QInputDialog>
#include <QMessageBox>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QEvent>
#include <QApplication>

static const char *HELPER = "/usr/lib/wignix-menu/wignix-netconf";
static const int MAX_MATCHES = 14;
static const int MAX_RECENT = 4;

TimezoneMenu::TimezoneMenu(QWidget *parent)
    : QToolButton(parent), m_menu(new QMenu(this)), m_search(new QLineEdit(m_menu)), m_clock(new QTimer(this))
{
    setText(QStringLiteral("TZ"));
    setToolButtonStyle(Qt::ToolButtonTextOnly);
    setPopupMode(QToolButton::InstantPopup);
    setAutoRaise(true);
    setMenu(m_menu);

    const QList<QByteArray> ids = QTimeZone::availableTimeZoneIds();
    for (const QByteArray &id : ids) {
        const QString z = QString::fromLatin1(id);
        /* the geographic names only; the UTC+N aliases are found by offset */
        if (z.contains(QLatin1Char('/')) && !z.startsWith(QLatin1String("Etc/")) && !z.startsWith(QLatin1String("SystemV/")))
            m_zones << z;
    }
    m_zones.sort();

    m_search->setPlaceholderText(tr("City, region or UTC+5, -8, +05:30"));
    m_search->setClearButtonEnabled(true);
    QWidgetAction *box = new QWidgetAction(m_menu);
    box->setDefaultWidget(m_search);
    m_menu->addAction(box);
    connect(m_search, &QLineEdit::textChanged, this, [this] { rebuild(); });
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        m_search->clear();
        rebuild();
        m_clock->start(15000);
        m_search->setFocus();
    });
    connect(m_menu, &QMenu::aboutToHide, this, [this] {
        m_clock->stop();
        /* the button would otherwise keep its hover look until the pointer returns */
        setAttribute(Qt::WA_UnderMouse, false);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(this, &leave);
        update();
    });
    connect(m_clock, &QTimer::timeout, this, [this] { rebuild(); });
    setToolTip(current());
}

QString TimezoneMenu::current() const
{
    const QString target = QFileInfo(QStringLiteral("/etc/localtime")).symLinkTarget();
    const int at = target.indexOf(QLatin1String("zoneinfo/"));
    if (at >= 0)
        return target.mid(at + 9);
    return QString::fromLatin1(QTimeZone::systemTimeZoneId());
}

static QString recentFile()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QStringLiteral("/wignix-menu");
    QDir().mkpath(dir);
    return dir + QStringLiteral("/timezones");
}

QStringList TimezoneMenu::recent() const
{
    QStringList out;
    QFile f(recentFile());
    if (f.open(QIODevice::ReadOnly)) {
        const QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &l : lines)
            if (m_zones.contains(l.trimmed()) && !out.contains(l.trimmed()))
                out << l.trimmed();
    }
    const QString now = current();
    if (!now.isEmpty() && !out.contains(now))
        out.prepend(now);
    while (out.size() > MAX_RECENT)
        out.removeLast();
    return out;
}

void TimezoneMenu::remember(const QString &zone)
{
    QStringList list = recent();
    list.removeAll(zone);
    list.prepend(zone);
    while (list.size() > MAX_RECENT)
        list.removeLast();
    QFile f(recentFile());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(list.join(QLatin1Char('\n')).toUtf8() + "\n");
}

/* "America/Los_Angeles   14:05  UTC-8" */
QString TimezoneMenu::describe(const QString &zone) const
{
    const QTimeZone tz(zone.toLatin1());
    const QDateTime now = QDateTime::currentDateTime().toTimeZone(tz);
    const int off = tz.offsetFromUtc(now);
    const int h = qAbs(off) / 3600, m = (qAbs(off) % 3600) / 60;
    QString utc = QStringLiteral("UTC%1%2").arg(off < 0 ? QLatin1Char('-') : QLatin1Char('+')).arg(h);
    if (m)
        utc += QStringLiteral(":%1").arg(m, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1   %2  %3").arg(QString(zone).replace(QLatin1Char('_'), QLatin1Char(' ')), now.toString(QStringLiteral("HH:mm")), utc);
}

/* A query is a UTC offset ("+5", "-8", "utc+5:30", "+0530") or part of a name. */
QStringList TimezoneMenu::matches(const QString &query) const
{
    const QString q = query.trimmed();
    QStringList out;
    if (q.isEmpty())
        return out;
    QRegularExpression offRe(QStringLiteral("^(?:utc|gmt)?\\s*([+-])\\s*(\\d{1,2})(?::?(\\d{2}))?$"), QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch m = offRe.match(q);
    if (m.hasMatch()) {
        int want = m.captured(2).toInt() * 3600 + m.captured(3).toInt() * 60;
        if (m.captured(1) == QLatin1String("-"))
            want = -want;
        const QDateTime now = QDateTime::currentDateTimeUtc();
        for (const QString &z : m_zones) {
            if (QTimeZone(z.toLatin1()).offsetFromUtc(now) == want)
                out << z;
            if (out.size() >= MAX_MATCHES)
                break;
        }
        return out;
    }
    const QString needle = QString(q).replace(QLatin1Char(' '), QLatin1Char('_'));
    for (const QString &z : m_zones) {
        if (z.contains(needle, Qt::CaseInsensitive))
            out << z;
        if (out.size() >= MAX_MATCHES)
            break;
    }
    return out;
}

void TimezoneMenu::rebuild()
{
    for (QAction *a : m_entries) {
        m_menu->removeAction(a);
        a->deleteLater();
    }
    m_entries.clear();
    auto add = [this](const QString &text, const QString &zone, bool checked) {
        QAction *a = new QAction(text, m_menu);
        if (zone.isEmpty()) {
            a->setEnabled(false);
        } else {
            a->setCheckable(true);
            a->setChecked(checked);
            connect(a, &QAction::triggered, this, [this, zone] { choose(zone); });
        }
        m_menu->addAction(a);
        m_entries << a;
    };
    const QString now = current();
    const QStringList found = matches(m_search->text());
    if (!m_search->text().trimmed().isEmpty()) {
        if (found.isEmpty())
            add(tr("no time zone matches"), QString(), false);
        for (const QString &z : found)
            add(describe(z), z, z == now);
        QAction *sep = m_menu->addSeparator();
        m_entries << sep;
    }
    add(tr("Recent"), QString(), false);
    const QStringList rec = recent();
    for (const QString &z : rec)
        add(describe(z), z, z == now);
    setToolTip(now);
}

void TimezoneMenu::choose(const QString &zone)
{
    QProcess p;
    p.start(QStringLiteral("sudo"), { QStringLiteral("-n"), QString::fromLatin1(HELPER), QStringLiteral("tz"), zone });
    p.waitForFinished(15000);
    if (p.exitCode() != 0) {
        bool ok = false;
        const QString pw = QInputDialog::getText(nullptr, tr("Time zone"), tr("Your password, to change the time zone:"), QLineEdit::Password, QString(), &ok);
        if (!ok)
            return;
        QProcess q;
        q.start(QStringLiteral("sudo"), { QStringLiteral("-S"), QStringLiteral("-p"), QString(), QString::fromLatin1(HELPER), QStringLiteral("tz"), zone });
        q.write((pw + QLatin1Char('\n')).toLocal8Bit());
        q.closeWriteChannel();
        q.waitForFinished(15000);
        if (q.exitCode() != 0) {
            QMessageBox::warning(nullptr, tr("Time zone"), QString::fromLocal8Bit(q.readAllStandardError()).trimmed());
            return;
        }
    }
    remember(zone);
    setToolTip(zone);
    /* A running program keeps the zone it started with (glibc reads
     * /etc/localtime once), so the clock dockapp is restarted; Window Maker
     * puts it back in its dock slot. */
    QProcess::execute(QStringLiteral("pkill"), { QStringLiteral("-x"), QStringLiteral("wmclock") });
    QProcess::startDetached(QStringLiteral("wmclock"), {});
}
