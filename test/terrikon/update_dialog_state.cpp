/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <QApplication>
#include <QLabel>
#include <QStackedWidget>
#include <QTextEdit>
#include <cassert>

// The model is a stand-in. The native dialog's actual switch statements
// (extracted by check_update_dialog_state.sh) drive real Qt widgets.
#define qtr(s) QString::fromUtf8(s)
struct UpdateModel
{
    enum Status { Unchecked, Checking, UpToDate, NeedUpdate, CheckFailed, Downloading, Installing };
    Status status = Unchecked;
    QString error;
    int checkCalls = 0;
    int downloadCalls = 0;
    Status updateStatus() const { return status; }
    QString getVersion() const { return QStringLiteral("4.0.0-terrikon.9"); }
    QString getError() const { return error; }
    QString getDescription() const { return QStringLiteral("Release notes"); }
    void checkUpdate(bool explicitCheck) { assert(explicitCheck); ++checkCalls; }
    void download() { ++downloadCalls; }
};

struct Dialog
{
    QStackedWidget stack;
    UpdateModel model;
    UpdateModel *m_model = &model;
    struct UI
    {
        QStackedWidget *stackedWidget;
        QWidget *updateRequestPage;
        QWidget *updateDialogPage;
        QWidget *updateNotifyPage;
        QLabel *updateDialogLabel;
        QLabel *updateNotifyLabel;
        QTextEdit *updateNotifyTextEdit;
    } ui{&stack, new QWidget, new QWidget, new QWidget, new QLabel,
         new QLabel, new QTextEdit};
    Dialog()
    {
        stack.addWidget(ui.updateRequestPage);
        stack.addWidget(ui.updateDialogPage);
        stack.addWidget(ui.updateNotifyPage);
        ui.updateDialogLabel->setParent(ui.updateDialogPage);
        ui.updateNotifyLabel->setParent(ui.updateNotifyPage);
        ui.updateNotifyTextEdit->setParent(ui.updateNotifyPage);
    }
    void updateUI()
    {
#include "update_ui.inc"
    }
    void checkOrDownload()
    {
#include "update_action.inc"
    }
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    Dialog dialog;
    const auto show = [&](UpdateModel::Status status, const QString &error = {}) {
        dialog.model.status = status;
        dialog.model.error = error;
        dialog.updateUI();
    };
    show(UpdateModel::Unchecked);
    assert(dialog.stack.currentWidget() == dialog.ui.updateRequestPage);
    dialog.checkOrDownload();
    assert(dialog.model.checkCalls == 1);
    show(UpdateModel::Checking);
    assert(dialog.ui.updateDialogLabel->text() == QStringLiteral("Checking for updates..."));
    show(UpdateModel::Downloading);
    assert(dialog.stack.currentWidget() == dialog.ui.updateDialogPage);
    assert(dialog.ui.updateDialogLabel->text() == QStringLiteral("Downloading the update..."));
    dialog.checkOrDownload();
    assert(dialog.model.downloadCalls == 0);

    show(UpdateModel::Installing);
    assert(dialog.stack.currentWidget() == dialog.ui.updateDialogPage);
    assert(dialog.ui.updateDialogLabel->text() == QStringLiteral("Installing the update..."));
    dialog.checkOrDownload();
    assert(dialog.model.downloadCalls == 0 && dialog.model.checkCalls == 1);

    show(UpdateModel::NeedUpdate, QStringLiteral("Could not start the installer."));
    assert(dialog.stack.currentWidget() == dialog.ui.updateNotifyPage);
    assert(dialog.ui.updateNotifyLabel->text().endsWith(QStringLiteral("Could not start the installer.")));
    dialog.checkOrDownload();
    assert(dialog.model.downloadCalls == 1);

    // Cancellation returns to NeedUpdate without an obsolete error.
    show(UpdateModel::Downloading);
    show(UpdateModel::NeedUpdate);
    assert(dialog.ui.updateNotifyLabel->text() == QStringLiteral("Terrikon 4.0.0-terrikon.9 is available."));
    dialog.checkOrDownload();
    assert(dialog.model.downloadCalls == 2);

    show(UpdateModel::CheckFailed, QStringLiteral("Connection closed."));
    assert(dialog.stack.currentWidget() == dialog.ui.updateDialogPage);
    assert(dialog.ui.updateDialogLabel->text() == QStringLiteral("Could not check for updates. Connection closed."));
    dialog.checkOrDownload();
    assert(dialog.model.checkCalls == 2);
    show(UpdateModel::UpToDate);
    assert(dialog.ui.updateDialogLabel->text() == QStringLiteral("You have the latest version of Terrikon."));
}
