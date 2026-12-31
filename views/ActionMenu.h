//
// Author  : Sylvain Deguire (VA2OPS)
// Date    : May 2026
// Purpose : Action drop-down menu
//

#pragma once

#include <QMenu>

class ActionMenu : public QMenu
{
    Q_OBJECT

public:
    // listOnly: the app runs outside a mode (Mail Viewer) - no modem, so the
    // station list can be seen and managed but nothing can be dialled.
    explicit ActionMenu(bool touchMode, QWidget *parent = nullptr, bool listOnly = false);

signals:
    void composeRequested();
    void connectRequested();
    void positionRequested();
    void formsUpdateRequested();
    void openInBrowserRequested();
    void p2pListenRequested();
    void p2pConnectRequested();
    void aboutRequested();
    void closeRequested();
};
