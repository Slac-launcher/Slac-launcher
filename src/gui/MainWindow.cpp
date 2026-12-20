#include "MainWindow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QElapsedTimer>
#include <QIcon>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QRegularExpression>
#include <QPixmap>
#include <QHBoxLayout>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QMimeData>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <memory>
#include <mutex>

#include "AccountsDialog.h"
#include "Async.h"
#include "Common.h"
#include "CreateInstanceDialog.h"
#include "ProgressDialog.h"
#include "Skins.h"
#include "GameLog.h"
#include "discord.hpp"
#include "InstanceDialog.h"
#include "mods.hpp"
#include "SettingsDialog.h"
#include "ThemeToggle.h"
#include "UpdateDialog.h"
#include "ExportDialog.h"
#include "updater.hpp"

namespace {

    QString shortSubtitle(const Instance& in) {
        QString s = qs(in.mcVersion) + QStringLiteral("  •  ") + loaderName(in.loader);
        if (!in.loaderVersion.empty()) s += " " + qs(in.loaderVersion);
        return s;
    }

    QWidget* makeCard(const Instance& in) {
        auto* w = new QWidget;
        w->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(10, 8, 10, 8);
        h->setSpacing(12);

        auto* icon = new QLabel;
        icon->setPixmap(avatarPixmap(qs(in.name), loaderColor(in.loader), 40));
        icon->setFixedSize(40, 40);
        h->addWidget(icon);

        auto* v = new QVBoxLayout;
        v->setSpacing(1);
        auto* name = new QLabel(qs(in.name));
        QFont f = name->font();
        f.setBold(true);
        f.setPointSize(11);
        name->setFont(f);
        v->addWidget(name);
        v->addWidget(makeLabel(shortSubtitle(in), "muted"));
        h->addLayout(v, 1);
        return w;
    }

void openSecretWindow(QWidget* parent) {
    static QPointer<QDialog> win;
    if (win) {
        win->raise();
        win->activateWindow();
        return;
    }

    win = new QDialog(parent);
    win->setAttribute(Qt::WA_DeleteOnClose);
    win->setWindowTitle("Секретное окно");
    win->resize(600, 400);

    auto* layout = new QVBoxLayout(win);
    layout->setContentsMargins(22, 18, 22, 16);
    layout->setSpacing(10);

    auto* title = makeLabel("Все стасы пидарасы а эти исключение:", "title");
    title->setAlignment(Qt::AlignHCenter);
    title->setWordWrap(true);
    layout->addWidget(title);

    const QString leftImage = ":/stas1.png";
    const QString rightImage = ":/stas2.png";
    const int imageSize = 360;

    auto makeImage = [imageSize](const QString& path) {
        QPixmap pix(path);
        if (pix.isNull()) pix = QPixmap(":/logo.png");
        auto* img = new QLabel;
        img->setPixmap(pix.scaled(imageSize, imageSize, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        return img;
    };
    auto* images = new QHBoxLayout;
    images->addWidget(makeImage(leftImage));
    images->addStretch(1);
    images->addWidget(makeImage(rightImage));
    layout->addLayout(images);

    layout->addStretch(1);
    win->show();
}

class LogoClickCounter : public QObject {
public:
    LogoClickCounter(QWidget* logo, QWidget* window) : QObject(logo), window_(window) {
        logo->installEventFilter(this);
        logo->setCursor(Qt::PointingHandCursor);
    }

protected:
    bool eventFilter(QObject* obj, QEvent* e) override {
        if (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonDblClick) {
            if (!timer_.isValid() || timer_.elapsed() > 600) clicks_ = 0;
            timer_.restart();
            if (++clicks_ >= 4) {
                clicks_ = 0;
                openSecretWindow(window_);
            }
            return true;
        }
        return QObject::eventFilter(obj, e);
    }

private:
    QWidget* window_;
    QElapsedTimer timer_;
    int clicks_ = 0;
};

}

MainWindow::MainWindow(Launcher& launcher, QWidget* parent) : QMainWindow(parent), L(launcher) {
    setWindowTitle(QStringLiteral("Slac Launcher ") + QString::fromUtf8(kAppVersion));
    resize(1040, 680);
    setMinimumSize(880, 580);
    setAcceptDrops(true);
    buildUi();

    QPointer<MainWindow> self(this);
    L.onStatus = [self](const std::string& s) {
        const QString q = qs(s);
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, q]() {
                if (self) self->onStatusMessage(q);
            },
            Qt::QueuedConnection);
        };

    L.onProgress = [self](long long done, long long total, const std::string& stage) {
        const QString q = qs(stage);
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, done, total, q]() {
                if (self) self->onProgress(done, total, q);
            },
            Qt::QueuedConnection);
        };

    struct OutputBuffer {
        std::mutex m;
        QString inst;
        QStringList lines;
        bool scheduled = false;
    };
    auto out = std::make_shared<OutputBuffer>();
    L.onGameOutput = [out](const std::string& inst, const std::string& line) {
        std::lock_guard<std::mutex> lk(out->m);
        const QString i = qs(inst);
        if (!out->lines.isEmpty() && out->inst != i) {
            QMetaObject::invokeMethod(
                QCoreApplication::instance(), [i = out->inst, l = out->lines]() { GameLog::instance().append(i, l); },
                Qt::QueuedConnection);
            out->lines.clear();
        }
        out->inst = i;
        out->lines << qs(line);
        if (out->scheduled) return;
        out->scheduled = true;
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [out]() {
                QTimer::singleShot(150, QCoreApplication::instance(), [out]() {
                    QString inst;
                    QStringList lines;
                    {
                        std::lock_guard<std::mutex> lk(out->m);
                        inst = out->inst;
                        lines.swap(out->lines);
                        out->scheduled = false;
                    }
                    GameLog::instance().append(inst, lines);
                });
            },
            Qt::QueuedConnection);
    };
    DiscordPresence::instance().setEnabled(L.cfg.discordRpc);
    updatePresence(QString());
    connect(&GameLog::instance(), &GameLog::runningChanged, this,
            [this](const QString& inst, bool on) { updatePresence(on ? inst : QString()); });
    connect(&GameLog::instance(), &GameLog::stopRequested, this, [this](const QString& inst) {
        if (inst == runningName_) stopGame();
    });

    reload();
    refreshAccountChip();

    QTimer::singleShot(2500, this, [this] { checkUpdates(true); });
}

void MainWindow::buildUi() {
    auto* central = new QWidget;
    setCentralWidget(central);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(26, 20, 26, 14);
    root->setSpacing(16);

    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    auto* logoImg = new QLabel;
    logoImg->setPixmap(QPixmap(":/logo.png").scaled(40, 40, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    logoImg->setFixedSize(40, 40);
    new LogoClickCounter(logoImg, this);
    top->addWidget(logoImg);
    top->addWidget(makeLabel("SLAC", "logo"));
    top->addWidget(makeLabel("LAUNCHER", "muted"), 0, Qt::AlignBottom);
    auto* verLabel = makeLabel(QStringLiteral("v") + QString::fromUtf8(kAppVersion), "small");
    verLabel->setToolTip(T("Версия лаунчера"));
    top->addSpacing(6);
    top->addWidget(verLabel, 0, Qt::AlignBottom);
    top->addStretch();
    updateBtn = new QPushButton(T("Обновления"));
    updateBtn->setMinimumHeight(44);
    updateBtn->setToolTip(T("Проверить, есть ли новая версия лаунчера"));
    settingsBtn = new QPushButton(T("Настройки"));
    settingsBtn->setMinimumHeight(44);
    accountBtn = new QPushButton;
    accountBtn->setProperty("variant", "account");
    accountBtn->setIconSize(QSize(30, 30));
    accountBtn->setMinimumHeight(44);
    accountBtn->setCursor(Qt::PointingHandCursor);
    auto* themeBtn = new ThemeToggle;
    themeBtn->setToolTip(g_lightTheme ? T("Тёмная тема") : T("Светлая тема"));
    connect(themeBtn, &QAbstractButton::clicked, this, [this, themeBtn] {
        if (themeTransitionRunning()) return;
        switchThemeAnimated(themeBtn->mapToGlobal(themeBtn->rect().center()), themeBtn, [this, themeBtn] {
            themeBtn->animateTo(g_lightTheme);
            themeBtn->setToolTip(g_lightTheme ? T("Тёмная тема") : T("Светлая тема"));
            L.cfg.lightTheme = g_lightTheme;
            try {
                L.saveConfig();
            } catch (...) {
            }
        });
    });
    top->addWidget(themeBtn);
    top->addWidget(updateBtn);
    top->addWidget(settingsBtn);
    top->addWidget(accountBtn);
    root->addLayout(top);

    auto* body = new QHBoxLayout;
    body->setSpacing(18);

    auto* left = new QVBoxLayout;
    left->setSpacing(10);
    left->addWidget(makeLabel(T("Мои сборки"), "h2"));
    list = new QListWidget;
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    left->addWidget(list, 1);
    newBtn = new QPushButton(T("+  Новая сборка"));
    newBtn->setProperty("variant", "primary");
    newBtn->setMinimumHeight(44);
    left->addWidget(newBtn);
    auto* leftWrap = new QWidget;
    leftWrap->setLayout(left);
    leftWrap->setFixedWidth(340);
    body->addWidget(leftWrap);

    stack = new QStackedWidget;

    auto* empty = new QWidget;
    empty->setObjectName("card");
    auto* ev = new QVBoxLayout(empty);
    ev->addStretch();
    auto* e0 = new QLabel;
    e0->setPixmap(QPixmap(":/logo.png").scaled(110, 110, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    e0->setAlignment(Qt::AlignCenter);
    ev->addWidget(e0);
    ev->addSpacing(10);
    auto* e1 = makeLabel(T("Здесь пока пусто"), "title");
    e1->setAlignment(Qt::AlignCenter);
    auto* e2 = makeLabel(T("Создайте первую сборку кнопкой слева"), "muted");
    e2->setAlignment(Qt::AlignCenter);
    ev->addWidget(e1);
    ev->addWidget(e2);
    ev->addStretch();
    stack->addWidget(empty);

    auto* card = new QWidget;
    card->setObjectName("card");
    auto* cv = new QVBoxLayout(card);
    cv->setContentsMargins(30, 28, 30, 26);
    cv->setSpacing(10);
    titleLabel = makeLabel("", "title");
    subLabel = makeLabel("", "muted");
    cv->addWidget(titleLabel);
    cv->addWidget(subLabel);
    auto* chips = new QHBoxLayout;
    chips->setSpacing(8);
    ramChip = makeLabel("", "chip");
    groupChip = makeLabel("", "chip");
    modsChip = makeLabel("", "chip");
    chips->addWidget(ramChip);
    chips->addWidget(modsChip);
    chips->addWidget(groupChip);
    chips->addStretch();
    cv->addSpacing(6);
    cv->addLayout(chips);
    cv->addStretch();
    pathLabel = makeLabel("", "small");
    pathLabel->setWordWrap(true);
    cv->addWidget(pathLabel);
    cv->addSpacing(6);

    playBtn = new QPushButton(T("Играть"));
    playBtn->setProperty("variant", "primary");
    playBtn->setMinimumHeight(56);
    QFont pf = playBtn->font();
    pf.setPointSize(13);
    pf.setBold(true);
    playBtn->setFont(pf);
    stopBtn = new QPushButton(T("Остановить"));
    stopBtn->setProperty("variant", "danger");
    stopBtn->setMinimumHeight(56);
    stopBtn->setMinimumWidth(170);
    stopBtn->setFont(pf);
    stopBtn->setEnabled(false);
    auto* playRow = new QHBoxLayout;
    playRow->setSpacing(10);
    playRow->addWidget(playBtn, 1);
    playRow->addWidget(stopBtn);
    cv->addLayout(playRow);

    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    instSettingsBtn = new QPushButton(T("Настройки"));
    instSettingsBtn->setMinimumHeight(40);
    consoleBtn = new QPushButton(T("Консоль"));
    consoleBtn->setMinimumHeight(40);
    folderBtn = new QPushButton(T("Папка"));
    exportBtn = new QPushButton(T("Экспорт"));
    exportBtn->setToolTip(T("Сохранить сборку в файл Modrinth, CurseForge или Slac Launcher"));
    deleteBtn = new QPushButton(T("Удалить"));
    deleteBtn->setProperty("variant", "danger");
    row->addWidget(instSettingsBtn);
    row->addWidget(consoleBtn);
    row->addWidget(folderBtn);
    row->addWidget(exportBtn);
    row->addStretch();
    row->addWidget(deleteBtn);
    cv->addLayout(row);
    stack->addWidget(card);

    body->addWidget(stack, 1);
    root->addLayout(body, 1);

    auto* bottom = new QHBoxLayout;
    statusLabel = makeLabel(T("Готово"), "small");
    progress = new QProgressBar;
    progress->setRange(0, 0);
    progress->setFixedWidth(220);
    progress->setTextVisible(false);
    progress->hide();
    bottom->addWidget(statusLabel, 1);
    bottom->addWidget(progress);
    root->addLayout(bottom);

    connect(newBtn, &QPushButton::clicked, this, [this] { openCreate(); });
    connect(accountBtn, &QPushButton::clicked, this, [this] { openAccounts(); });
    connect(settingsBtn, &QPushButton::clicked, this, [this] { openSettings(); });
    connect(updateBtn, &QPushButton::clicked, this, [this] { checkUpdates(); });
    connect(playBtn, &QPushButton::clicked, this, [this] { play(); });
    connect(stopBtn, &QPushButton::clicked, this, [this] { stopGame(); });
    connect(instSettingsBtn, &QPushButton::clicked, this, [this] { openInstanceSettings(); });
    connect(consoleBtn, &QPushButton::clicked, this, [this] { openInstanceSettings(InstanceDialog::Console); });
    connect(folderBtn, &QPushButton::clicked, this, [this] { openFolder(); });
    connect(exportBtn, &QPushButton::clicked, this, [this] { openExport(); });
    connect(deleteBtn, &QPushButton::clicked, this, [this] { deleteInstance(); });
    connect(list, &QListWidget::currentItemChanged, this, [this] { updateDetails(); });
    connect(list, &QListWidget::itemDoubleClicked, this, [this] { play(); });
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(list, &QListWidget::customContextMenuRequested, this, [this](const QPoint& p) { showInstanceMenu(p); });
}

int MainWindow::currentIndex() const {
    auto* it = list->currentItem();
    if (!it) return -1;
    return it->data(Qt::UserRole).toInt();
}

void MainWindow::reload(const QString& select) {
    instances = L.listInstances();
    std::sort(instances.begin(), instances.end(), [](const Instance& a, const Instance& b) {
        const int g = qs(a.group).compare(qs(b.group), Qt::CaseInsensitive);
        if (g != 0) return g < 0;
        return qs(a.name).compare(qs(b.name), Qt::CaseInsensitive) < 0;
        });

    list->blockSignals(true);
    list->clear();
    QString lastGroup;
    int selectRow = -1, firstRow = -1;
    for (size_t i = 0; i < instances.size(); i++) {
        const Instance& in = instances[i];
        const QString g = qs(in.group);
        if (!g.isEmpty() && g != lastGroup) {
            auto* h = new QListWidgetItem(g.toUpper(), list);
            h->setFlags(Qt::NoItemFlags);
            h->setData(Qt::UserRole, -1);
            h->setForeground(QColor("#7d879c"));
            QFont f = h->font();
            f.setBold(true);
            f.setPointSize(8);
            h->setFont(f);
            h->setSizeHint(QSize(0, 30));
        }
        lastGroup = g;
        auto* item = new QListWidgetItem(list);
        item->setData(Qt::UserRole, static_cast<int>(i));
        item->setSizeHint(QSize(0, 62));
        list->setItemWidget(item, makeCard(in));
        if (firstRow < 0) firstRow = list->row(item);
        if (!select.isEmpty() && qs(in.name) == select) selectRow = list->row(item);
    }
    list->blockSignals(false);

    if (selectRow >= 0) list->setCurrentRow(selectRow);
    else if (firstRow >= 0) list->setCurrentRow(firstRow);
    updateDetails();
}

void MainWindow::updateDetails() {
    const int idx = currentIndex();
    if (idx < 0 || idx >= static_cast<int>(instances.size())) {
        stack->setCurrentIndex(0);
        return;
    }
    const Instance& in = instances[static_cast<size_t>(idx)];
    stack->setCurrentIndex(1);
    titleLabel->setText(qs(in.name));
    QString sub = "Minecraft " + qs(in.mcVersion) + QStringLiteral("  •  ") + loaderName(in.loader);
    if (!in.loaderVersion.empty()) sub += " " + qs(in.loaderVersion);
    subLabel->setText(sub);
    ramChip->setText(QString(T("ОЗУ: %1 МБ")).arg(in.memoryMb));
    groupChip->setVisible(!in.group.empty());
    groupChip->setText(T("Группа: ") + qs(in.group));
    pathLabel->setText(qpath(in.dir));
    const size_t mods = scanInstalled(in, ContentType::Mod).size();
    modsChip->setVisible(in.loader != "vanilla");
    modsChip->setText(QString(T("Модов: %1")).arg(mods));
}

void MainWindow::refreshAccountChip() {
    const int ai = selectedAccountIndex(L);
    if (ai < 0 || ai >= static_cast<int>(L.accounts.accounts.size())) {
        accountBtn->setIcon(QIcon(avatarPixmap("+", QColor("#7c5cff"), 30)));
        accountBtn->setText(T("  Добавить аккаунт"));
        return;
    }
    const Account& a = L.accounts.accounts[static_cast<size_t>(ai)];
    accountBtn->setIcon(QIcon(accountAvatar(L, a, 30)));
    QPointer<MainWindow> self(this);
    ensureSkins(L, this, [self] {
        if (self) self->refreshAccountChip();
        });
    accountBtn->setText("  " + qs(a.username) + QStringLiteral("   •   ") + accountTypeLabel(a.type));
}

void MainWindow::setState(State s, const QString& text) {
    state_ = s;
    const bool idle = s == State::Idle, prep = s == State::Preparing, run = s == State::Running;
    list->setEnabled(!prep);
    newBtn->setEnabled(!prep);
    accountBtn->setEnabled(!prep);
    settingsBtn->setEnabled(!prep);
    instSettingsBtn->setEnabled(!prep);
    stopBtn->setEnabled(prep || run);
    stopBtn->setText(prep ? T("Отменить") : T("Остановить"));
    folderBtn->setEnabled(!prep);
    exportBtn->setEnabled(!prep);
    deleteBtn->setEnabled(idle);
    playBtn->setEnabled(idle);
    playBtn->setText(run ? T("Игра запущена") : prep ? T("Подготовка...") : T("Играть"));
    progress->setVisible(prep);
    updateDetails();
    if (!text.isEmpty()) statusLabel->setText(text);
}

void MainWindow::onStatusMessage(const QString& s) {
    if (s.startsWith(T("Запуск игры"))) {
        setState(State::Running, T("Игра запущена"));
        GameLog::instance().setRunning(runningName_, true);
        return;
    }
    statusLabel->setText(s);
}

void MainWindow::onProgress(long long done, long long total, const QString& stage) {
    if (total <= 0) {
        if (progressDlg_) {
            progressDlg_->hide();
            progressDlg_->deleteLater();
        }
        return;
    }
    if (!progressDlg_) {
        QWidget* parent = QApplication::activeModalWidget();
        progressDlg_ = new ProgressDialog(parent ? parent : this);
        connect(progressDlg_, &ProgressDialog::cancelRequested, this, [this] { L.cancelDownload(); });
        progressDlg_->show();
    }
    progressDlg_->setProgress(done, total, stage);
}

void MainWindow::openAccounts() {
    AccountsDialog dlg(L, this);
    dlg.exec();
    refreshAccountChip();
}

void MainWindow::openCreate(const QString& importFile) {
    CreateInstanceDialog dlg(L, this);
    if (!importFile.isEmpty()) dlg.startImport(importFile);
    if (dlg.exec() == QDialog::Accepted) {
        reload(dlg.createdName());
        statusLabel->setText(T("Сборка создана: ") + dlg.createdName());
    }
}

void MainWindow::openSettings() {
    SettingsDialog dlg(L, this);
    if (dlg.exec() == QDialog::Accepted && dlg.languageChanged()) retranslate();
}

void MainWindow::updatePresence(const QString& runningInstance) {
    DiscordActivity a;
    std::string repo = kUpdateRepo;
    const std::string gh = "https://github.com/";
    const std::string raw =
        repo.rfind(gh, 0) == 0 ? "https://raw.githubusercontent.com/" + repo.substr(gh.size()) + "/master/resources/" : "";
    if (!raw.empty()) a.largeImage = raw + "logo.png";
    a.largeText = std::string("Slac Launcher v") + kAppVersion;
    a.buttonLabel = "Slac Launcher";
    a.buttonUrl = repo;
    a.startTime = QDateTime::currentSecsSinceEpoch();
    const Instance* inst = nullptr;
    for (const auto& i : instances)
        if (!runningInstance.isEmpty() && qs(i.name) == runningInstance) inst = &i;
    if (inst) {
        a.details = ss(T("Играет в Minecraft ") + qs(inst->mcVersion));
        a.state = ss(loaderName(inst->loader) + QStringLiteral(" • ") + qs(inst->name));
        if (!raw.empty()) a.smallImage = raw + "minecraft.png";
        a.smallText = "Minecraft " + inst->mcVersion;
    } else {
        a.details = ss(T("В лаунчере"));
    }
    DiscordPresence::instance().setActivity(a);
}

void MainWindow::retranslate() {
    const int idx = currentIndex();
    const QString keep = idx >= 0 ? qs(instances[static_cast<size_t>(idx)].name) : QString();
    const QString status = state_ == State::Idle ? T("Готово") : statusLabel->text();

    buildUi();
    reload(keep);
    updatePresence(state_ == State::Running ? runningName_ : QString());
    refreshAccountChip();
    setState(state_, status);

    instWindows_.removeAll(nullptr);
    const auto windows = instWindows_;
    for (const auto& w : windows) {
        bool busy = false;
        for (auto* d : w->findChildren<QDialog*>())
            if (d->isVisible()) busy = true;
        if (busy) continue;
        const fs::path dir = w->instanceDir();
        const int page = w->currentPage();
        const QRect geo = w->geometry();
        const bool wasMax = w->isMaximized();
        instWindows_.removeAll(w);
        w->close();
        for (const auto& in : instances)
            if (in.dir == dir) {
                openInstanceWindow(in, page);
                if (auto* nw = findInstanceWindow(dir)) {
                    nw->setGeometry(geo);
                    if (wasMax) nw->showMaximized();
                }
                break;
            }
    }
}

void MainWindow::openInstanceSettings(int page) {
    const int idx = currentIndex();
    if (idx < 0) return;
    openInstanceWindow(instances[static_cast<size_t>(idx)], page);
}

InstanceDialog* MainWindow::findInstanceWindow(const fs::path& dir) {
    instWindows_.removeAll(nullptr);
    for (auto& w : instWindows_)
        if (w && w->instanceDir() == dir) return w;
    return nullptr;
}

void MainWindow::openInstanceWindow(const Instance& in, int page) {
    if (auto* w = findInstanceWindow(in.dir)) {
        w->showPage(page);
        if (w->isMinimized()) w->showNormal();
        w->raise();
        w->activateWindow();
        return;
    }
    auto* w = new InstanceDialog(L, in, nullptr, page);
    w->setWindowIcon(windowIcon());
    instWindows_ << w;
    connect(w, &InstanceDialog::changed, this, [this](const QString& oldName, const QString& newName) {
        if (state_ == State::Preparing) return;
        const int idx = currentIndex();
        QString keep = idx >= 0 ? qs(instances[static_cast<size_t>(idx)].name) : QString();
        if (keep == oldName) keep = newName;
        if (runningName_ == oldName) runningName_ = newName;
        reload(keep);
    });
    w->show();
}

void MainWindow::closeEvent(QCloseEvent* e) {
    for (auto& w : instWindows_)
        if (w) w->close();
    QMainWindow::closeEvent(e);
}

void MainWindow::stopGame() {
    if (state_ == State::Preparing) {
        L.cancelDownload();
        statusLabel->setText(T("Отменяю..."));
    } else if (state_ == State::Running) {
        stopRequested_ = true;
        L.stopGame();
        statusLabel->setText(T("Останавливаю игру..."));
    }
}

void MainWindow::openFolder() {
    const int idx = currentIndex();
    if (idx < 0) return;
    const Instance& in = instances[static_cast<size_t>(idx)];
    fs::create_directories(in.gameDir());
    QDesktopServices::openUrl(QUrl::fromLocalFile(qpath(in.gameDir())));
}

void MainWindow::deleteInstance() {
    const int idx = currentIndex();
    if (idx < 0) return;
    const Instance in = instances[static_cast<size_t>(idx)];
    const auto answer = QMessageBox::question(
        this, T("Удалить сборку"),
        T("Удалить «") + qs(in.name) + T("» вместе с мирами, модами и настройками?\nЭто нельзя отменить."),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;
    if (auto* w = findInstanceWindow(in.dir)) w->close();
    std::error_code ec;
    fs::remove_all(in.dir, ec);
    if (ec) {
        QMessageBox::critical(this, "Slac Launcher", qs(ec.message()));
        return;
    }
    reload();
    statusLabel->setText(T("Сборка удалена"));
}

void MainWindow::play() {
    const int idx = currentIndex();
    if (idx < 0 || state_ != State::Idle) return;

    if (L.accounts.accounts.empty()) {
        QMessageBox::information(this, "Slac Launcher", T("Сначала добавьте аккаунт."));
        openAccounts();
        if (L.accounts.accounts.empty()) return;
    }
    const int ai = selectedAccountIndex(L);
    if (ai < 0) return;

    const Instance inst = instances[static_cast<size_t>(idx)];
    auto acc = std::make_shared<Account>(L.accounts.accounts[static_cast<size_t>(ai)]);
    auto refreshed = std::make_shared<bool>(false);
    auto exitCode = std::make_shared<int>(0);

    stopRequested_ = false;
    runningName_ = qs(inst.name);
    GameLog::instance().clear(runningName_);
    setState(State::Preparing, T("Подготовка..."));
    if (inst.openConsole) openInstanceWindow(inst, InstanceDialog::Console);
    runAsync(
        this,
        [this, inst, acc, refreshed, exitCode]() {
            refreshAccount(*acc, L.msClientId());
            *refreshed = true;
            *exitCode = L.play(inst, *acc);
        },
        [this, ai, acc, refreshed, exitCode](const QString& err) {
            GameLog::instance().setRunning(runningName_, false);
            if (*refreshed && ai < static_cast<int>(L.accounts.accounts.size())) {
                L.accounts.accounts[static_cast<size_t>(ai)] = *acc;
                L.accounts.save();
            }
            setState(State::Idle);
            if (err == QString::fromUtf8(kCancelled)) {
                statusLabel->setText(T("Загрузка отменена"));
            }
            else if (!err.isEmpty()) {
                statusLabel->setText(T("Ошибка запуска"));
                QMessageBox::critical(this, "Slac Launcher", err);
            }
            else if (stopRequested_) {
                statusLabel->setText(T("Игра остановлена"));
            }
            else {
                statusLabel->setText(T("Игра завершилась (код ") + QString::number(*exitCode) + ")");
            }
        });
}
void MainWindow::showInstanceMenu(const QPoint& pos) {
    QListWidgetItem* it = list->itemAt(pos);
    if (!it || it->data(Qt::UserRole).toInt() < 0) return;
    list->setCurrentItem(it);
    const int idx = currentIndex();
    if (idx < 0) return;
    const Instance& in = instances[static_cast<size_t>(idx)];
    const bool busyThis = state_ != State::Idle && runningName_ == qs(in.name);

    QMenu menu(this);
    QAction* playA = menu.addAction(T("Играть"));
    playA->setEnabled(state_ == State::Idle);
    QAction* settingsA = menu.addAction(T("Настройки"));
    QAction* folderA = menu.addAction(T("Папка"));
    QAction* exportA = menu.addAction(T("Экспорт..."));
    exportA->setEnabled(state_ != State::Preparing);
    menu.addSeparator();
    QAction* renameA = menu.addAction(T("Переименовать..."));
    renameA->setEnabled(!busyThis && state_ != State::Preparing);
    QAction* deleteA = menu.addAction(T("Удалить"));
    deleteA->setEnabled(state_ == State::Idle);

    QAction* chosen = menu.exec(list->viewport()->mapToGlobal(pos));
    if (chosen == playA) play();
    else if (chosen == settingsA) openInstanceSettings();
    else if (chosen == folderA) openFolder();
    else if (chosen == exportA) openExport();
    else if (chosen == renameA) renameInstance();
    else if (chosen == deleteA) deleteInstance();
}

void MainWindow::renameInstance() {
    const int idx = currentIndex();
    if (idx < 0) return;
    Instance in = instances[static_cast<size_t>(idx)];
    if (state_ != State::Idle && runningName_ == qs(in.name)) {
        QMessageBox::warning(this, T("Переименовать"), T("Сначала закройте игру."));
        return;
    }
    bool ok = false;
    const QString name = QInputDialog::getText(this, T("Переименовать"), T("Новое название сборки:"), QLineEdit::Normal,
                                               qs(in.name), &ok)
                             .trimmed();
    if (!ok || name.isEmpty() || name == qs(in.name)) return;
    if (name.contains(QRegularExpression("[\\\\/:*?\"<>|]")) || name.endsWith('.')) {
        QMessageBox::warning(this, T("Переименовать"),
                             T("Название не должно быть пустым и содержать символы  \\ / : * ? \" < > |"));
        return;
    }
    int reopenPage = -1;
    if (auto* w = findInstanceWindow(in.dir)) {
        reopenPage = w->currentPage();
        instWindows_.removeAll(w);
        w->close();
    }
    const QString oldName = qs(in.name);
    in.name = ss(name);
    try {
        L.updateInstance(in);
    } catch (const std::exception& e) {
        QMessageBox::critical(this, T("Переименовать"), qs(e.what()));
        reload(oldName);
        return;
    }
    reload(name);
    statusLabel->setText(T("Сборка переименована: ") + name);
    if (reopenPage >= 0) openInstanceWindow(in, reopenPage);
}

void MainWindow::checkUpdates(bool silent) {
    if (checkingUpdates_) return;
    checkingUpdates_ = true;
    updateBtn->setEnabled(false);
    if (!silent) statusLabel->setText(T("Проверяю обновления..."));
    auto rel = std::make_shared<ReleaseInfo>();
    runAsync(
        this, [rel]() { *rel = fetchLatestRelease(kUpdateRepo); },
        [this, rel, silent](const QString& err) {
            checkingUpdates_ = false;
            updateBtn->setEnabled(true);
            if (!err.isEmpty()) {
                if (silent) return;
                statusLabel->setText(T("Не удалось проверить обновления"));
                QMessageBox::warning(this, T("Обновления"), T("Не удалось проверить обновления:\n\n") + err);
                return;
            }
            if (!isNewerVersion(rel->version, kAppVersion)) {
                if (silent) return;
                statusLabel->setText(T("Обновлений нет"));
                QMessageBox::information(this, T("Обновления"),
                                         QString(T("У вас последняя версия лаунчера (%1).")).arg(QString::fromUtf8(kAppVersion)));
                return;
            }
            statusLabel->setText(QString(T("Доступна новая версия %1")).arg(qs(rel->version)));
            showUpdateDialog(*rel);
        });
}

void MainWindow::showUpdateDialog(const ReleaseInfo& rel) {
    if (QApplication::activeModalWidget()) {
        QPointer<MainWindow> self(this);
        QTimer::singleShot(3000, this, [self, rel] {
            if (self) self->showUpdateDialog(rel);
        });
        return;
    }
    UpdateDialog dlg(rel, state_ == State::Idle, this);
    dlg.exec();
}

void MainWindow::openExport() {
    const int idx = currentIndex();
    if (idx < 0) return;
    ExportDialog dlg(L, instances[static_cast<size_t>(idx)], this);
    dlg.exec();
}

QString MainWindow::packFromDrop(const QMimeData* mime) const {
    if (!mime || !mime->hasUrls()) return {};
    for (const QUrl& u : mime->urls()) {
        if (!u.isLocalFile()) continue;
        const QString f = u.toLocalFile();
        for (const char* ext : {".mrpack", ".zip", ".slacpack"})
            if (f.endsWith(QString::fromLatin1(ext), Qt::CaseInsensitive) && QFileInfo(f).isFile()) return f;
    }
    return {};
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (state_ == State::Preparing || packFromDrop(e->mimeData()).isEmpty()) return;
    e->acceptProposedAction();
    statusBeforeDrag_ = statusLabel->text();
    statusLabel->setText(T("Отпустите файл, чтобы импортировать сборку"));
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent* e) {
    statusLabel->setText(statusBeforeDrag_);
    QMainWindow::dragLeaveEvent(e);
}

void MainWindow::dropEvent(QDropEvent* e) {
    const QString file = packFromDrop(e->mimeData());
    statusLabel->setText(statusBeforeDrag_);
    if (file.isEmpty()) return;
    e->acceptProposedAction();
    QTimer::singleShot(0, this, [this, file] { openImport(file); });
}

void MainWindow::openImport(const QString& file) {
    if (state_ == State::Preparing) return;
    if (QApplication::activeModalWidget()) {
        QTimer::singleShot(500, this, [this, file] { openImport(file); });
        return;
    }
    if (isMinimized()) showNormal();
    raise();
    activateWindow();
    openCreate(file);
}
