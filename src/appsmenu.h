/* WigNix: the bold "Menu" at the left end of the bar: every application with
 * a desktop file, grouped the way the Window Maker root menu groups them,
 * available whatever window is active. */
#pragma once

#include <QToolButton>
#include <QMenu>

class AppsMenu : public QToolButton
{
    Q_OBJECT
public:
    explicit AppsMenu(QWidget *parent = nullptr);

private:
    QMenu *m_menu;
    void rebuild();
    static void launch(const QString &exec, bool terminal);
};
