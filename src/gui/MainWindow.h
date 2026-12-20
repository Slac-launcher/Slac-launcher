#pragma once
#include <QMainWindow>
#include <QList>
#include <QPointer>
#include <vector>
#include "ProgressDialog.h"
#include "launcher.hpp"
#include "updater.hpp"

class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class InstanceDialog;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(Launcher& launcher, QWidget* parent = nullptr);
    void retranslate();
    void openImport(const QString& file);
    void updatePresence(const QString& runningInstance);

protected:
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    enum class State { Idle, Preparing, Running };

    void buildUi();
    void reload(const QString& select = QString());
    int currentIndex() const;
    void updateDetails();
    void refreshAccountChip();
    void setState(State s, const QString& text = QString());
    void onStatusMessage(const QString& s);
    void onProgress(long long done, long long total, const QString& stage);

    void openAccounts();
    void openCreate(const QString& importFile = QString());
    QString packFromDrop(const class QMimeData* mime) const;
    QString statusBeforeDrag_;
    void openSettings();
    void checkUpdates(bool silent = false);
    void showUpdateDialog(const ReleaseInfo& rel);
    void openInstanceSettings(int page = 0);
    void stopGame();
    void openFolder();
    void openExport();
    void deleteInstance();
    void renameInstance();
    void showInstanceMenu(const QPoint& pos);
    void play();

    Launcher& L;
    QPointer<ProgressDialog> progressDlg_;
    std::vector<Instance> instances;
    State state_ = State::Idle;

    QListWidget* list = nullptr;
    QStackedWidget* stack = nullptr;
    QLabel* titleLabel = nullptr;
    QLabel* subLabel = nullptr;
    QLabel* ramChip = nullptr;
    QLabel* groupChip = nullptr;
    QLabel* pathLabel = nullptr;
    QLabel* statusLabel = nullptr;
    QProgressBar* progress = nullptr;
    QPushButton* newBtn = nullptr;
    QPushButton* accountBtn = nullptr;
    QPushButton* settingsBtn = nullptr;
    QPushButton* updateBtn = nullptr;
    bool checkingUpdates_ = false;
    QPushButton* playBtn = nullptr;
    QPushButton* stopBtn = nullptr;
    QPushButton* instSettingsBtn = nullptr;
    QLabel* modsChip = nullptr;
    bool stopRequested_ = false;
    QString runningName_;
    QPushButton* consoleBtn = nullptr;
    QList<QPointer<InstanceDialog>> instWindows_;
    InstanceDialog* findInstanceWindow(const fs::path& dir);
    void openInstanceWindow(const Instance& in, int page);
    QPushButton* folderBtn = nullptr;
    QPushButton* exportBtn = nullptr;
    QPushButton* deleteBtn = nullptr;
};
