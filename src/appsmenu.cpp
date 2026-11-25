/* WigNix: see appsmenu.h. */
#include "appsmenu.h"
#include <QApplication>
#include <QEvent>

#include <QDir>
#include <QFile>
#include <QFont>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QTextStream>

AppsMenu::AppsMenu(QWidget *parent) : QToolButton(parent), m_menu(new QMenu(this))
{
    setText(QStringLiteral("Menu"));
    QFont f = font();
    f.setBold(true);
    setFont(f);
    setAutoRaise(true);
    setPopupMode(QToolButton::InstantPopup);
    setToolButtonStyle(Qt::ToolButtonTextOnly);
    setMenu(m_menu);
    connect(m_menu, &QMenu::aboutToHide, this, [this] {
        /* the button would otherwise keep its hover look until the pointer returns */
        setAttribute(Qt::WA_UnderMouse, false);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(this, &leave);
        update();
    });
    connect(m_menu, &QMenu::aboutToShow, this, &AppsMenu::rebuild);
}

/* the first known main category wins, as in wmmenugen */
static QString categoryTitle(const QString &categories)
{
    static const struct { const char *key; const char *title; } table[] = {
        { "AudioVideo", "Audio && Video" }, { "Audio", "Audio" }, { "Video", "Video" },
        { "Development", "Development" }, { "Education", "Education" }, { "Game", "Games" },
        { "Graphics", "Graphics" }, { "Network", "Network" }, { "Office", "Office" },
        { "Science", "Science" }, { "Settings", "Settings" }, { "System", "System" },
        { "Utility", "Utilities" },
    };
    const QStringList cats = categories.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QString &c : cats)
        for (const auto &t : table)
            if (c == QLatin1String(t.key))
                return QString::fromLatin1(t.title);
    return QStringLiteral("Other");
}

void AppsMenu::rebuild()
{
    m_menu->clear();
    QMap<QString, QMap<QString, QPair<QString, bool>>> groups; /* category -> name -> (exec, terminal) */
    const QStringList dirs = { QStringLiteral("/usr/share/applications"), QStringLiteral("/usr/local/share/applications"),
                               QDir::homePath() + QStringLiteral("/.local/share/applications") };
    for (const QString &dir : dirs) {
        const QStringList files = QDir(dir).entryList({ QStringLiteral("*.desktop") }, QDir::Files);
        for (const QString &file : files) {
            QFile f(dir + QLatin1Char('/') + file);
            if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
                continue;
            QTextStream in(&f);
            bool entry = false, display = true, terminal = false, application = false;
            QString name, exec, categories;
            while (!in.atEnd()) {
                const QString line = in.readLine().trimmed();
                if (line.startsWith(QLatin1Char('['))) {
                    if (entry)
                        break;
                    entry = (line == QLatin1String("[Desktop Entry]"));
                    continue;
                }
                if (!entry || line.isEmpty() || line.startsWith(QLatin1Char('#')))
                    continue;
                const int eq = line.indexOf(QLatin1Char('='));
                if (eq < 0)
                    continue;
                const QString key = line.left(eq).trimmed(), value = line.mid(eq + 1).trimmed();
                if (key == QLatin1String("Name") && name.isEmpty())
                    name = value;
                else if (key == QLatin1String("Exec"))
                    exec = value;
                else if (key == QLatin1String("Categories"))
                    categories = value;
                else if (key == QLatin1String("Type"))
                    application = (value == QLatin1String("Application"));
                else if ((key == QLatin1String("NoDisplay") || key == QLatin1String("Hidden")) && value == QLatin1String("true"))
                    display = false;
                else if (key == QLatin1String("Terminal"))
                    terminal = (value == QLatin1String("true"));
            }
            if (!application || !display || name.isEmpty() || exec.isEmpty())
                continue;
            groups[categoryTitle(categories)].insert(name, qMakePair(exec, terminal));
        }
    }
    for (auto g = groups.constBegin(); g != groups.constEnd(); ++g) {
        QMenu *sub = m_menu->addMenu(g.key());
        for (auto a = g.value().constBegin(); a != g.value().constEnd(); ++a) {
            const QString exec = a.value().first;
            const bool terminal = a.value().second;
            QAction *act = sub->addAction(a.key());
            connect(act, &QAction::triggered, this, [exec, terminal] { launch(exec, terminal); });
        }
    }
    if (groups.isEmpty()) {
        QAction *none = m_menu->addAction(tr("No applications found"));
        none->setEnabled(false);
    }
}

void AppsMenu::launch(const QString &exec, bool terminal)
{
    QString cmd = exec;
    cmd.remove(QRegularExpression(QStringLiteral("%[fFuUdDnNickvm]")));
    cmd = cmd.simplified();
    if (terminal)
        QProcess::startDetached(QStringLiteral("urxvt"), { QStringLiteral("-e"), QStringLiteral("sh"), QStringLiteral("-c"), cmd });
    else
        QProcess::startDetached(QStringLiteral("sh"), { QStringLiteral("-c"), cmd });
}
