#include "JavaDialog.h"

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>
#include <memory>

#include "Async.h"
#include "Common.h"

namespace {
QString forVersions(int major) {
    switch (major) {
        case 8: return T("Minecraft 1.16.5 и старше");
        case 16: return "Minecraft 1.17";
        case 17: return "Minecraft 1.18 – 1.20.4";
        case 21: return "Minecraft 1.20.5 – 1.21.x";
        case 25: return T("Minecraft 26.1 и новее");
    }
    return QString();
}
}

JavaDialog::JavaDialog(Launcher& launcher, bool selectMode, QWidget* parent, int recommendedMajor)
    : QDialog(parent), L(launcher), selectMode_(selectMode), recommended_(recommendedMajor) {
    setWindowTitle("Java");
    resize(640, 520);
    setMinimumSize(560, 420);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(26, 22, 26, 18);
    root->setSpacing(10);
    root->addWidget(makeLabel(T("Установка Java"), "title"));
    auto* about = makeLabel(T("Это сборки Java от Mojang — те же, что использует официальный лаунчер. "
                            "При «автоматическом» выборе лаунчер сам скачает нужную Java при первом запуске сборки; "
                            "здесь её можно поставить заранее."),
                            "muted");
    about->setWordWrap(true);
    root->addWidget(about);

    list_ = new QListWidget;
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    root->addWidget(list_, 1);

    status_ = makeLabel("", "small");
    status_->setWordWrap(true);
    root->addWidget(status_);

    auto* buttons = new QHBoxLayout;
    installBtn_ = new QPushButton(T("Установить"));
    installBtn_->setProperty("variant", "primary");
    removeBtn_ = new QPushButton(T("Удалить"));
    removeBtn_->setProperty("variant", "danger");
    folderBtn_ = new QPushButton(T("Папка"));
    useBtn_ = new QPushButton(T("Использовать"));
    useBtn_->setProperty("variant", "primary");
    useBtn_->setVisible(selectMode_);
    auto* close = new QPushButton(selectMode_ ? T("Отмена") : T("Закрыть"));
    buttons->addWidget(installBtn_);
    buttons->addWidget(removeBtn_);
    buttons->addWidget(folderBtn_);
    buttons->addStretch();
    buttons->addWidget(close);
    buttons->addWidget(useBtn_);
    root->addLayout(buttons);

    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(installBtn_, &QPushButton::clicked, this, [this] { install(); });
    connect(removeBtn_, &QPushButton::clicked, this, [this] { remove(); });
    connect(folderBtn_, &QPushButton::clicked, this, [this] {
        if (auto* rt = current()) {
            const fs::path dir = L.root / "java" / rt->component;
            QDesktopServices::openUrl(QUrl::fromLocalFile(qpath(fs::exists(dir) ? dir : L.root / "java")));
        }
    });
    connect(useBtn_, &QPushButton::clicked, this, [this] {
        auto* rt = current();
        if (!rt || !rt->installed) return;
        selected_ = qpath(rt->exe);
        accept();
    });
    connect(list_, &QListWidget::currentRowChanged, this, [this] { updateButtons(); });
    connect(list_, &QListWidget::itemDoubleClicked, this, [this] {
        auto* rt = current();
        if (!rt) return;
        if (!rt->installed) install();
        else if (selectMode_) useBtn_->click();
    });
    refresh();
}

const JavaRuntime* JavaDialog::current() const {
    auto* it = list_->currentItem();
    if (!it) return nullptr;
    const int i = it->data(Qt::UserRole).toInt();
    return i >= 0 && i < static_cast<int>(runtimes_.size()) ? &runtimes_[static_cast<size_t>(i)] : nullptr;
}

void JavaDialog::updateButtons() {
    auto* rt = current();
    installBtn_->setEnabled(!busy_ && rt);
    installBtn_->setText(rt && rt->installed && rt->installedVersion != rt->version ? T("Обновить")
                         : rt && rt->installed                                     ? T("Переустановить")
                                                                                   : T("Установить"));
    removeBtn_->setEnabled(!busy_ && rt && rt->installed);
    folderBtn_->setEnabled(rt != nullptr);
    useBtn_->setEnabled(!busy_ && rt && rt->installed);
}

void JavaDialog::refresh() {
    runtimes_ = L.installedJavaRuntimes();
    render();
    status_->setText(T("Получаю список Java..."));
    auto res = std::make_shared<std::vector<JavaRuntime>>();
    runAsync(
        this, [this, res]() { *res = L.javaRuntimes(); },
        [this, res](const QString& err) {
            if (!err.isEmpty()) {
                status_->setText(err);
                return;
            }
            runtimes_ = std::move(*res);
            status_->setText(QString());
            render();
        });
}

void JavaDialog::render() {
    const QString keep = current() ? qs(current()->component) : QString();
    list_->clear();
    int pick = -1;
    for (size_t i = 0; i < runtimes_.size(); i++) {
        const JavaRuntime& rt = runtimes_[i];
        auto* item = new QListWidgetItem(list_);
        item->setData(Qt::UserRole, static_cast<int>(i));
        item->setSizeHint(QSize(0, 58));

        auto* w = new QWidget;
        w->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(10, 6, 12, 6);
        h->setSpacing(12);
        auto* icon = new QLabel;
        icon->setFixedSize(38, 38);
        icon->setPixmap(avatarPixmap(QString::number(rt.major), rt.installed ? QColor("#22a559") : QColor("#3b4478"), 38));
        h->addWidget(icon);
        auto* v = new QVBoxLayout;
        v->setSpacing(1);
        auto* title = new QLabel(QString("Java %1").arg(rt.major) + (rt.version.empty() ? QString() : "  (" + qs(rt.version) + ")"));
        QFont f = title->font();
        f.setBold(true);
        title->setFont(f);
        QString sub = qs(rt.component);
        const QString mc = forVersions(rt.major);
        if (!mc.isEmpty()) sub += "  •  " + mc;
        v->addWidget(title);
        v->addWidget(makeLabel(sub, "small"));
        h->addLayout(v, 1);
        if (recommended_ > 0 && rt.major == recommended_) {
            auto* rec = makeLabel(T("нужна этой сборке"), "small");
            setThemedStyle(rec, "color: #8b9bff;");
            h->addWidget(rec);
        }
        QString state = rt.installed ? (rt.installedVersion != rt.version && !rt.installedVersion.empty()
                                            ? T("установлена ") + qs(rt.installedVersion) + T(", есть новее")
                                            : QString(T("✓ установлена")))
                                     : QString(T("не установлена"));
        auto* st = makeLabel(state, rt.installed ? "chip" : "small");
        h->addWidget(st);
        list_->setItemWidget(item, w);

        if (qs(rt.component) == keep) pick = static_cast<int>(i);
        if (pick < 0 && recommended_ > 0 && rt.major == recommended_) pick = static_cast<int>(i);
    }
    if (list_->count() > 0) list_->setCurrentRow(pick >= 0 ? pick : 0);
    if (runtimes_.empty()) status_->setText(T("Java пока не установлена."));
    updateButtons();
}

void JavaDialog::install() {
    auto* rt = current();
    if (!rt || busy_) return;
    const std::string comp = rt->component;
    const QString name = QString("Java %1").arg(rt->major);
    busy_ = true;
    updateButtons();
    status_->setText(T("Скачиваю ") + name + T("... (прогресс — в отдельном окне)"));
    runAsync(
        this, [this, comp]() { L.installJava(comp); },
        [this, name](const QString& err) {
            busy_ = false;
            if (err == QString::fromUtf8(kCancelled)) status_->setText(T("Установка отменена"));
            else if (!err.isEmpty()) {
                status_->setText(T("Ошибка"));
                QMessageBox::critical(this, "Java", err);
            } else
                status_->setText(name + T(" установлена"));
            const QString keepStatus = status_->text();
            refresh();
            status_->setText(keepStatus);
        });
}

void JavaDialog::remove() {
    auto* rt = current();
    if (!rt || !rt->installed || busy_) return;
    if (QMessageBox::question(this, "Java", QString(T("Удалить Java %1 (%2)?")).arg(rt->major).arg(qs(rt->component)),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;
    try {
        L.removeJava(rt->component);
    } catch (const std::exception& e) {
        QMessageBox::critical(this, "Java", qs(e.what()));
    }
    refresh();
}
