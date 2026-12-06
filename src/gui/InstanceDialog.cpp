#include "InstanceDialog.h"

#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QGuiApplication>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QShowEvent>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QDesktopServices>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QKeyEvent>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QStackedWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <memory>

#include "Async.h"
#include "Common.h"
#include "GameLog.h"
#include "ImageUtil.h"
#include "JavaDialog.h"
#include "ConfigPage.h"
#include "WorldsPage.h"
#include "ModVersionDialog.h"
#include "ModsDialog.h"
#include "mods.hpp"

namespace {

struct TypeWords {
    QString title;
    QString many;
    QString genitive;
};

TypeWords words(ContentType t) {
    switch (t) {
        case ContentType::Mod: return {T("Моды"), T("моды"), T("модов")};
        case ContentType::ResourcePack: return {T("Ресурспаки"), T("ресурспаки"), T("ресурспаков")};
        case ContentType::Shader: return {T("Шейдеры"), T("шейдеры"), T("шейдеров")};
        case ContentType::DataPack: return {T("Наборы данных"), T("наборы данных"), T("наборов данных")};
    }
    return {};
}

QString sizeText(long long b) {
    if (b >= 1024 * 1024) return QString::number(b / 1048576.0, 'f', 1) + T(" МБ");
    if (b >= 1024) return QString::number(b / 1024.0, 'f', 0) + T(" КБ");
    return QString::number(b) + T(" Б");
}

bool chooseUpdates(QWidget* parent, std::vector<InstalledItem>& items, const QString& note) {
    QDialog dlg(parent);
    dlg.setWindowTitle(T("Обновления"));
    dlg.setWindowModality(Qt::WindowModal);
    dlg.resize(640, 520);
    auto* v = new QVBoxLayout(&dlg);
    v->setContentsMargins(22, 18, 22, 16);
    v->setSpacing(8);

    int total = 0;
    for (auto& it : items)
        if (it.hasUpdate()) total++;
    v->addWidget(makeLabel(QString(T("Найдено обновлений: %1")).arg(total), "h2"));
    v->addWidget(makeLabel(T("Отметьте, что обновить:"), "muted"));

    auto* list = new QListWidget;
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    for (size_t i = 0; i < items.size(); i++) {
        const InstalledItem& it = items[i];
        if (!it.hasUpdate()) continue;
        const QString from = it.version.empty() ? qs(it.baseName()) : qs(it.version);
        auto* li = new QListWidgetItem(QString("%1\n%2  →  %3").arg(qs(it.displayTitle()), from, qs(it.newVersion)), list);
        li->setFlags(li->flags() | Qt::ItemIsUserCheckable);
        li->setCheckState(Qt::Checked);
        li->setData(Qt::UserRole, static_cast<int>(i));
        li->setSizeHint(QSize(0, 48));
        li->setToolTip(qs(it.fileName) + QStringLiteral("  →  ") + qs(it.newFileName));
    }
    v->addWidget(list, 1);
    if (!note.isEmpty()) {
        auto* n = makeLabel(note.trimmed(), "small");
        n->setWordWrap(true);
        v->addWidget(n);
    }

    auto* buttons = new QHBoxLayout;
    auto* all = new QPushButton(T("Выбрать все"));
    auto* none = new QPushButton(T("Снять все"));
    auto* cancel = new QPushButton(T("Отмена"));
    auto* ok = new QPushButton;
    ok->setProperty("variant", "primary");
    ok->setMinimumWidth(200);
    buttons->addWidget(all);
    buttons->addWidget(none);
    buttons->addStretch();
    buttons->addWidget(cancel);
    buttons->addWidget(ok);
    v->addLayout(buttons);

    auto refresh = [list, ok] {
        int n = 0;
        for (int r = 0; r < list->count(); r++)
            if (list->item(r)->checkState() == Qt::Checked) n++;
        ok->setText(QString(T("Обновить выбранные (%1)")).arg(n));
        ok->setEnabled(n > 0);
    };
    auto setAll = [list](bool on) {
        for (int r = 0; r < list->count(); r++) list->item(r)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    };
    QObject::connect(list, &QListWidget::itemChanged, &dlg, [refresh] { refresh(); });
    QObject::connect(all, &QPushButton::clicked, &dlg, [setAll] { setAll(true); });
    QObject::connect(none, &QPushButton::clicked, &dlg, [setAll] { setAll(false); });
    QObject::connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
    refresh();

    if (dlg.exec() != QDialog::Accepted) return false;
    for (int r = 0; r < list->count(); r++) {
        if (list->item(r)->checkState() == Qt::Checked) continue;
        InstalledItem& it = items[static_cast<size_t>(list->item(r)->data(Qt::UserRole).toInt())];
        it.newFileName.clear();
        it.newUrl.clear();
        it.newVersion.clear();
    }
    return true;
}

class ContentPage : public QWidget {
public:
    ContentPage(Launcher& launcher, Instance* inst, ContentType type, QWidget* parent = nullptr)
        : QWidget(parent), L(launcher), inst_(inst), type_(type) {
        const TypeWords w = words(type_);
        auto* root = new QHBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(16);

        auto* side = new QVBoxLayout;
        side->setSpacing(8);
        updateBtn_ = new QPushButton(T("Обновить ") + w.many);
        downloadBtn_ = new QPushButton(T("Скачать ") + w.many);
        downloadBtn_->setProperty("variant", "primary");
        folderBtn_ = new QPushButton(T("Папка с ") + (type_ == ContentType::Mod ? QString(T("модами"))
                                                   : type_ == ContentType::Shader ? QString(T("шейдерами"))
                                                   : type_ == ContentType::DataPack ? QString(T("наборами данных"))
                                                                                  : QString(T("ресурспаками"))));
        toggleBtn_ = new QPushButton(T("Включить / выключить"));
        removeBtn_ = new QPushButton(T("Удалить"));
        removeBtn_->setProperty("variant", "danger");
        changeVerBtn_ = new QPushButton(T("Изменить версию"));
        changeVerBtn_->setToolTip(T("Выберите мод в списке, чтобы поставить другую его версию"));
        for (auto* b : {downloadBtn_, updateBtn_, changeVerBtn_, folderBtn_}) {
            b->setMinimumHeight(40);
            side->addWidget(b);
        }
        side->addSpacing(10);
        side->addWidget(makeSeparator());
        side->addSpacing(10);
        side->addWidget(toggleBtn_);
        side->addWidget(removeBtn_);
        side->addSpacing(10);
        hint_ = makeLabel("", "small");
        hint_->setWordWrap(true);
        side->addWidget(hint_);
        side->addStretch();
        progress_ = new QProgressBar;
        progress_->setRange(0, 0);
        progress_->setTextVisible(false);
        progress_->hide();
        side->addWidget(progress_);
        auto* sideWrap = new QWidget;
        sideWrap->setLayout(side);
        sideWrap->setFixedWidth(210);
        root->addWidget(sideWrap);

        auto* right = new QVBoxLayout;
        right->setSpacing(8);
        auto* head = new QHBoxLayout;
        count_ = makeLabel("", "h2");
        filter_ = new QLineEdit;
        filter_->setPlaceholderText(T("Фильтр..."));
        filter_->setClearButtonEnabled(true);
        filter_->setFixedWidth(220);
        head->addWidget(count_, 1);
        head->addWidget(filter_);
        right->addLayout(head);
        list_ = new QListWidget;
        list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        right->addWidget(list_, 1);
        status_ = makeLabel("", "small");
        status_->setWordWrap(true);
        right->addWidget(status_);
        root->addLayout(right, 1);

        if (type_ == ContentType::Mod && inst_->loader == "vanilla") {
            hint_->setText(T("Моды работают только в сборках с загрузчиком модов (Fabric, Quilt, Forge или NeoForge)."));
            downloadBtn_->setEnabled(false);
        } else if (type_ == ContentType::Shader) {
            hint_->setText(inst_->loader == "vanilla"
                               ? T("Для шейдеров нужен мод Iris (на Forge — Oculus), а моды работают только в сборках с загрузчиком модов.")
                               : T("Для шейдеров нужен мод Iris (на Forge и NeoForge — Oculus или Iris), его можно скачать в разделе «Моды»."));
        } else if (type_ == ContentType::ResourcePack) {
            hint_->setText(T("Включить ресурспак можно в игре: Настройки → Пакеты ресурсов."));
        } else if (type_ == ContentType::DataPack) {
            hint_->setText(T("Наборы данных действуют только в этом мире. Новые подключаются при следующем входе в мир (или командой /reload)."));
        } else {
            hint_->setText(T("Квадратик слева — включить или выключить мод. Правый клик по моду — меню."));
        }
        list_->viewport()->installEventFilter(this);
        list_->installEventFilter(this);
        list_->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(list_, &QListWidget::customContextMenuRequested, this, [this](const QPoint& pos) { showMenu(pos); });
        connect(changeVerBtn_, &QPushButton::clicked, this, [this] { changeVersion(); });

        connect(downloadBtn_, &QPushButton::clicked, this, [this] { openCatalog(); });
        connect(updateBtn_, &QPushButton::clicked, this, [this] { checkAndUpdate(); });
        connect(folderBtn_, &QPushButton::clicked, this, [this] {
            const fs::path dir = contentDir(*inst_, type_);
            fs::create_directories(dir);
            QDesktopServices::openUrl(QUrl::fromLocalFile(qpath(dir)));
        });
        connect(toggleBtn_, &QPushButton::clicked, this, [this] { toggleSelected(); });
        connect(removeBtn_, &QPushButton::clicked, this, [this] { removeSelected(); });
        connect(filter_, &QLineEdit::textChanged, this, [this] { render(); });
        connect(list_, &QListWidget::itemSelectionChanged, this, [this] { updateButtons(); });
        updateButtons();
    }

protected:
    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (obj == list_->viewport()) {
            const auto t = ev->type();
            if (t == QEvent::MouseButtonPress || t == QEvent::MouseButtonDblClick || t == QEvent::MouseButtonRelease) {
                auto* me = static_cast<QMouseEvent*>(ev);
                const QPoint pos = me->position().toPoint();
                QListWidgetItem* it = list_->itemAt(pos);
                if (it && me->button() == Qt::LeftButton && (it->flags() & Qt::ItemIsUserCheckable) &&
                    pos.x() - list_->visualItemRect(it).left() < 34) {
                    if (t == QEvent::MouseButtonPress) toggleOne(it->data(Qt::UserRole).toInt());
                    return true;
                }
            }
        } else if (obj == list_ && ev->type() == QEvent::KeyPress) {
            auto* ke = static_cast<QKeyEvent*>(ev);
            if (ke->key() == Qt::Key_Space) {
                toggleSelected();
                return true;
            }
            if (ke->key() == Qt::Key_Delete) {
                removeSelected();
                return true;
            }
        }
        return QWidget::eventFilter(obj, ev);
    }

public:

    void ensureLoaded() {
        if (!loaded_) reload();
    }

    void reload() {
        loaded_ = true;
        items_ = scanInstalled(*inst_, type_);
        identified_ = false;
        render();
        const int token = ++token_;
        auto res = std::make_shared<std::vector<InstalledItem>>(items_);
        const Instance inst = *inst_;
        const ModApi api{L.curseforgeKey()};
        const ContentType type = type_;
        status_->setText(T("Получаю сведения из каталогов..."));
        runAsync(
            this, [res, inst, api, type]() { identifyInstalled(inst, type, *res, api); },
            [this, token, res](const QString&) {
                if (token != token_) return;
                items_ = std::move(*res);
                identified_ = true;
                status_->setText(QString());
                render();
                loadIcons();
            });
    }

private:
    void setBusy(bool busy, const QString& text = QString()) {
        busy_ = busy;
        progress_->setVisible(busy);
        if (!text.isNull()) status_->setText(text);
        updateButtons();
    }

    void updateButtons() {
        const bool has = !list_->selectedItems().isEmpty();
        updateBtn_->setEnabled(!busy_ && !items_.empty());
        downloadBtn_->setEnabled(!busy_ && !(type_ == ContentType::Mod && inst_->loader == "vanilla"));
        toggleBtn_->setEnabled(!busy_ && has);
        removeBtn_->setEnabled(!busy_ && has);
        const auto sel = selectedIndexes();
        changeVerBtn_->setEnabled(!busy_ && sel.size() == 1 && items_[sel[0]].known && !items_[sel[0]].isDir);
    }

    QPixmap iconFor(const InstalledItem& it, int size) const {
        auto c = imageCache().constFind(qs(it.iconUrl));
        if (c != imageCache().constEnd() && !c->isNull()) return roundedPixmap(*c, size, devicePixelRatioF());
        return avatarPixmap(qs(it.displayTitle()), it.isDir ? QColor("#4b5563") : QColor("#3b4478"), size);
    }

    void loadIcons() {
        const fs::path cacheDir = L.root / "cache" / "icons";
        QPointer<ContentPage> self(this);
        for (auto& it : items_)
            requestImage(this, cacheDir, qs(it.iconUrl), 144, [self](const QString& url) {
                if (!self || imageCache().value(url).isNull()) return;
                for (size_t i = 0; i < self->items_.size() && i < self->rowIcons_.size(); i++)
                    if (self->rowIcons_[i] && qs(self->items_[i].iconUrl) == url)
                        self->rowIcons_[i]->setPixmap(self->iconFor(self->items_[i], 36));
            });
    }

    void render() {
        const TypeWords w = words(type_);
        int enabled = 0, updates = 0;
        for (auto& it : items_) {
            if (it.enabled) enabled++;
            if (it.hasUpdate()) updates++;
        }
        QString head = QString(T("Установленные %1: %2")).arg(w.many).arg(items_.size());
        if (enabled != static_cast<int>(items_.size())) head += QString(T("  (включено %1)")).arg(enabled);
        count_->setText(head);

        const QString f = filter_->text().trimmed();
        list_->clear();
        rowIcons_.assign(items_.size(), nullptr);
        for (size_t i = 0; i < items_.size(); i++) {
            const InstalledItem& it = items_[i];
            const QString title = qs(it.displayTitle());
            if (!f.isEmpty() && !title.contains(f, Qt::CaseInsensitive) &&
                !qs(it.fileName).contains(f, Qt::CaseInsensitive))
                continue;
            auto* item = new QListWidgetItem(list_);
            item->setSizeHint(QSize(0, 56));
            item->setData(Qt::UserRole, static_cast<int>(i));
            item->setToolTip(it.description.empty() ? qs(it.fileName) : qs(it.description) + "\n\n" + qs(it.fileName));
            if (!it.isDir) {
                item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                item->setCheckState(it.enabled ? Qt::Checked : Qt::Unchecked);
            }

            auto* row = new QWidget;
            row->setAttribute(Qt::WA_TransparentForMouseEvents);
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(36, 6, 12, 6);
            h->setSpacing(12);
            auto* icon = new QLabel;
            icon->setFixedSize(36, 36);
            icon->setPixmap(iconFor(it, 36));
            rowIcons_[i] = icon;
            h->addWidget(icon);

            auto* v = new QVBoxLayout;
            v->setSpacing(1);
            auto* t = new ElidedLabel(title);
            QFont bf = t->font();
            bf.setBold(true);
            t->setFont(bf);
            if (!it.enabled) setThemedStyle(t, "color: #6b7280;");
            QStringList sub;
            if (!it.version.empty()) sub << qs(it.version);
            if (it.known) sub << modSourceName(it.source);
            sub << (it.isDir ? QString(T("папка")) : qs(it.baseName()) + "  •  " + sizeText(it.size));
            auto* s = new ElidedLabel(sub.join("  •  "));
            s->setProperty("role", "small");
            v->addWidget(t);
            v->addWidget(s);
            h->addLayout(v, 1);

            if (it.hasUpdate()) {
                auto* up = makeLabel(QStringLiteral("⬆ ") + qs(it.newVersion), "small");
                setThemedStyle(up, "color: #8b9bff;");
                up->setMaximumWidth(220);
                h->addWidget(up);
            }
            if (!it.enabled) {
                auto* off = makeLabel(T("выключен"), "chip");
                h->addWidget(off);
            }
            list_->setItemWidget(item, row);
        }
        if (items_.empty())
            status_->setText(QString(T("Пока нет %1. Нажмите «Скачать %2» или положите файлы в папку."))
                                 .arg(w.genitive, w.many));
        else if (updates > 0 && !busy_)
            status_->setText(QString(T("Доступно обновлений: %1")).arg(updates));
        updateButtons();
    }

    std::vector<size_t> selectedIndexes() const {
        std::vector<size_t> out;
        for (auto* it : list_->selectedItems()) {
            const int i = it->data(Qt::UserRole).toInt();
            if (i >= 0 && i < static_cast<int>(items_.size())) out.push_back(static_cast<size_t>(i));
        }
        return out;
    }

    void openCatalog() {
        ModsDialog dlg(L, *inst_, type_, this);
        dlg.setWindowModality(Qt::WindowModal);
        dlg.exec();
        if (dlg.changed()) reload();
    }

    void toggleOne(int i) {
        if (busy_ || i < 0 || i >= static_cast<int>(items_.size()) || items_[static_cast<size_t>(i)].isDir) return;
        InstalledItem& it = items_[static_cast<size_t>(i)];
        try {
            setItemEnabled(*inst_, type_, it, !it.enabled);
        } catch (const std::exception& e) {
            QMessageBox::warning(this, "Slac Launcher", qs(it.fileName) + ": " + qs(e.what()));
        }
        QMetaObject::invokeMethod(this, [this] { render(); }, Qt::QueuedConnection);
    }

    void showMenu(const QPoint& pos) {
        QListWidgetItem* clicked = list_->itemAt(pos);
        if (!clicked) return;
        if (!clicked->isSelected()) {
            list_->clearSelection();
            clicked->setSelected(true);
        }
        list_->setCurrentItem(clicked, QItemSelectionModel::NoUpdate);
        const auto sel = selectedIndexes();
        if (sel.empty()) return;

        bool anyEnabled = false, anyFile = false;
        for (auto i : sel) {
            if (items_[i].isDir) continue;
            anyFile = true;
            if (items_[i].enabled) anyEnabled = true;
        }
        const QString many = sel.size() > 1 ? QString("  (%1)").arg(sel.size()) : QString();

        QMenu menu(this);
        QAction* toggle = menu.addAction((anyEnabled ? T("Выключить") : T("Включить")) + many);
        toggle->setEnabled(!busy_ && anyFile);
        QAction* ver = nullptr;
        QAction* page = nullptr;
        if (sel.size() == 1) {
            ver = menu.addAction(T("Изменить версию..."));
            ver->setEnabled(changeVerBtn_->isEnabled());
            if (!items_[sel[0]].pageUrl.empty()) page = menu.addAction(T("Открыть страницу"));
        }
        QAction* folder = menu.addAction(T("Открыть папку"));
        menu.addSeparator();
        QAction* del = menu.addAction(T("Удалить") + many);
        del->setEnabled(!busy_);

        QAction* chosen = menu.exec(list_->viewport()->mapToGlobal(pos));
        if (!chosen) return;
        if (chosen == toggle) toggleSelected();
        else if (chosen == del) removeSelected();
        else if (chosen == ver) changeVersion();
        else if (chosen == page) QDesktopServices::openUrl(QUrl(qs(items_[sel[0]].pageUrl)));
        else if (chosen == folder) QDesktopServices::openUrl(QUrl::fromLocalFile(qpath(contentDir(*inst_, type_))));
    }

    void changeVersion() {
        if (busy_) return;
        const auto sel = selectedIndexes();
        if (sel.size() != 1 || !items_[sel[0]].known || items_[sel[0]].isDir) return;
        const InstalledItem item = items_[sel[0]];
        ModVersionDialog dlg(L, *inst_, type_, item, this);
        dlg.setWindowModality(Qt::WindowModal);
        if (dlg.exec() != QDialog::Accepted) return;
        const ModVersion v = dlg.selected();
        const QString title = qs(item.displayTitle());
        ++token_;
        setBusy(true, QString(T("Ставлю %1 %2...")).arg(title, qs(v.name)));
        auto work = std::make_shared<InstalledItem>(item);
        const Instance inst = *inst_;
        const ContentType type = type_;
        runAsync(
            this, [work, inst, type, v]() { switchVersion(inst, type, *work, v); },
            [this, title](const QString& err) {
                setBusy(false, QString());
                reload();
                if (!err.isEmpty()) QMessageBox::warning(this, T("Изменить версию"), title + ": " + err);
            });
    }

    void toggleSelected() {
        if (busy_) return;
        auto idx = selectedIndexes();
        if (idx.empty()) return;
        bool anyEnabled = false;
        for (auto i : idx)
            if (items_[i].enabled && !items_[i].isDir) anyEnabled = true;
        QStringList errors;
        for (auto i : idx) {
            try {
                setItemEnabled(*inst_, type_, items_[i], !anyEnabled);
            } catch (const std::exception& e) {
                errors << qs(items_[i].fileName) + ": " + qs(e.what());
            }
        }
        render();
        if (!errors.isEmpty()) QMessageBox::warning(this, "Slac Launcher", errors.join("\n"));
    }

    void removeSelected() {
        if (busy_) return;
        auto idx = selectedIndexes();
        if (idx.empty()) return;
        QStringList names;
        for (auto i : idx) names << qs(items_[i].displayTitle());
        const QString list = names.size() > 12 ? names.mid(0, 12).join("\n") + QString(T("\n... и ещё %1")).arg(names.size() - 12)
                                               : names.join("\n");
        if (QMessageBox::question(this, T("Удалить"), T("Удалить с диска?\n\n") + list, QMessageBox::Yes | QMessageBox::No,
                                  QMessageBox::No) != QMessageBox::Yes)
            return;
        QStringList errors;
        for (auto i : idx) {
            try {
                removeInstalled(*inst_, type_, items_[i]);
            } catch (const std::exception& e) {
                errors << qs(items_[i].fileName) + ": " + qs(e.what());
            }
        }
        reload();
        if (!errors.isEmpty()) QMessageBox::warning(this, "Slac Launcher", errors.join("\n"));
    }

    void checkAndUpdate() {
        if (busy_) return;
        ++token_;
        setBusy(true, T("Проверяю обновления..."));
        auto res = std::make_shared<std::vector<InstalledItem>>();
        auto found = std::make_shared<int>(0);
        const Instance inst = *inst_;
        const ModApi api{L.curseforgeKey()};
        const ContentType type = type_;
        runAsync(
            this,
            [res, found, inst, api, type]() {
                *res = scanInstalled(inst, type);
                identifyInstalled(inst, type, *res, api);
                *found = checkUpdates(inst, type, *res, api);
            },
            [this, res, found](const QString& err) {
                setBusy(false, QString());
                if (!err.isEmpty()) {
                    status_->setText(err);
                    return;
                }
                items_ = std::move(*res);
                identified_ = true;
                render();
                loadIcons();
                int unknown = 0;
                for (auto& it : items_)
                    if (!it.known) unknown++;
                const QString unknownNote =
                    unknown ? QString(T("\n\nНе опознано файлов: %1 — их можно обновить только вручную.")).arg(unknown) : QString();
                if (*found == 0) {
                    status_->setText(T("Все обновления установлены"));
                    QMessageBox::information(this, T("Обновления"), T("Новых версий нет.") + unknownNote);
                    return;
                }
                if (chooseUpdates(this, items_, unknownNote)) applyUpdates();
                else render();
            });
    }

    void applyUpdates() {
        setBusy(true, T("Обновляю..."));
        auto todo = std::make_shared<std::vector<InstalledItem>>(items_);
        auto errors = std::make_shared<QStringList>();
        auto done = std::make_shared<int>(0);
        const Instance inst = *inst_;
        const ContentType type = type_;
        QPointer<ContentPage> self(this);
        runAsync(
            this,
            [todo, errors, done, inst, type, self]() {
                int total = 0;
                for (auto& it : *todo)
                    if (it.hasUpdate()) total++;
                int n = 0;
                for (auto& it : *todo) {
                    if (!it.hasUpdate()) continue;
                    const QString msg = QString("[%1/%2] %3").arg(++n).arg(total).arg(qs(it.displayTitle()));
                    QMetaObject::invokeMethod(
                        QCoreApplication::instance(),
                        [self, msg]() {
                            if (self) self->status_->setText(msg);
                        },
                        Qt::QueuedConnection);
                    try {
                        applyUpdate(inst, type, it);
                        (*done)++;
                    } catch (const std::exception& e) {
                        *errors << qs(it.displayTitle()) + ": " + QString::fromUtf8(e.what());
                    }
                }
            },
            [this, errors, done](const QString&) {
                setBusy(false, QString(T("Обновлено: %1")).arg(*done));
                reload();
                status_->setText(QString(T("Обновлено: %1")).arg(*done));
                if (!errors->isEmpty())
                    QMessageBox::warning(this, T("Обновления"), T("Не удалось обновить:\n\n") + errors->join("\n\n"));
            });
    }

    Launcher& L;
    Instance* inst_;
    ContentType type_;
    std::vector<InstalledItem> items_;
    std::vector<QLabel*> rowIcons_;
    bool loaded_ = false;
    bool identified_ = false;
    bool busy_ = false;
    int token_ = 0;

    QLabel* count_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* hint_ = nullptr;
    QLineEdit* filter_ = nullptr;
    QListWidget* list_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* updateBtn_ = nullptr;
    QPushButton* downloadBtn_ = nullptr;
    QPushButton* folderBtn_ = nullptr;
    QPushButton* toggleBtn_ = nullptr;
    QPushButton* removeBtn_ = nullptr;
    QPushButton* changeVerBtn_ = nullptr;
};

class ConsolePage : public QWidget {
public:
    ConsolePage(Launcher& launcher, Instance* inst, QWidget* parent = nullptr)
        : QWidget(parent), L(launcher), inst_(inst) {
        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(8);

        auto* top = new QHBoxLayout;
        top->setSpacing(8);
        state_ = makeLabel("", "h2");
        autoScroll_ = new QCheckBox(T("Автопрокрутка"));
        autoScroll_->setChecked(true);
        auto* copy = new QPushButton(T("Копировать"));
        shareBtn_ = new QPushButton(T("Поделиться"));
        shareBtn_->setToolTip(T("Загрузить лог на mclo.gs и скопировать ссылку"));
        auto* clear = new QPushButton(T("Очистить"));
        auto* logs = new QPushButton(T("Папка логов"));
        stopBtn_ = new QPushButton(T("Остановить игру"));
        stopBtn_->setProperty("variant", "danger");
        top->addWidget(state_, 1);
        top->addWidget(autoScroll_);
        root->addLayout(top);
        auto* buttons = new QHBoxLayout;
        buttons->setSpacing(8);
        for (QPushButton* b : {copy, shareBtn_, clear, logs}) {
            b->setMinimumWidth(b->sizeHint().width());
            buttons->addWidget(b);
        }
        buttons->addStretch(1);
        stopBtn_->setMinimumWidth(stopBtn_->sizeHint().width());
        buttons->addWidget(stopBtn_);
        root->addLayout(buttons);

        view_ = new QPlainTextEdit;
        view_->setObjectName("console");
        view_->setReadOnly(true);
        view_->setMaximumBlockCount(20000);
        view_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
        view_->setPlaceholderText(T("Здесь появится вывод игры после запуска."));
        root->addWidget(view_, 1);
        auto* hint = makeLabel(T("Лог последнего запуска также сохраняется в файл console.log в папке сборки."), "small");
        root->addWidget(hint);

        auto& log = GameLog::instance();
        connect(&log, &GameLog::linesAdded, this, [this](const QString& inst, const QStringList& lines) {
            if (!loaded_ || inst != name()) return;
            if (shownToUser()) {
                addLines(lines);
                return;
            }
            pending_ << lines;
            if (pending_.size() > 20000) {
                pending_.clear();
                needsReload_ = true;
            }
        });
        connect(&log, &GameLog::cleared, this, [this](const QString& inst) {
            if (inst != name()) return;
            view_->clear();
            pending_.clear();
            needsReload_ = false;
        });
        connect(&log, &GameLog::runningChanged, this, [this](const QString& inst, bool) {
            if (inst == name()) updateState();
        });
        connect(copy, &QPushButton::clicked, this, [this] {
            QGuiApplication::clipboard()->setText(view_->toPlainText());
        });
        connect(shareBtn_, &QPushButton::clicked, this, [this] { share(); });
        connect(clear, &QPushButton::clicked, this, [this] { view_->clear(); });
        connect(logs, &QPushButton::clicked, this, [this] {
            const fs::path dir = inst_->gameDir() / "logs";
            QDesktopServices::openUrl(QUrl::fromLocalFile(qpath(fs::exists(dir) ? dir : inst_->dir)));
        });
        connect(stopBtn_, &QPushButton::clicked, this, [this] { GameLog::instance().requestStop(name()); });
        updateState();
    }

    void ensureLoaded() {
        if (loaded_) return;
        loaded_ = true;
        view_->setUpdatesEnabled(false);
        QStringList lines = GameLog::instance().lines(name());
        if (!GameLog::instance().hasSession(name())) {
            try {
                const std::string text = readFile(inst_->dir / "console.log");
                if (!text.empty()) {
                    lines << T("[Slac] Лог прошлого запуска:");
                    lines << QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())).split('\n');
                    while (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
                }
            } catch (...) {
            }
        }
        addLines(lines);
        view_->setUpdatesEnabled(true);
        scrollDown();
        updateState();
        window()->installEventFilter(this);
    }

protected:
    void showEvent(QShowEvent* e) override {
        QWidget::showEvent(e);
        flushPending();
    }
    bool eventFilter(QObject* obj, QEvent* e) override {
        if (obj == window() && (e->type() == QEvent::WindowStateChange || e->type() == QEvent::Show))
            QMetaObject::invokeMethod(this, [this] { flushPending(); }, Qt::QueuedConnection);
        return QWidget::eventFilter(obj, e);
    }

private:
    QString name() const { return qs(inst_->name); }

    void updateState() {
        const bool run = GameLog::instance().isRunning(name());
        state_->setText(run ? T("● Игра запущена") : T("Игра не запущена"));
        setThemedStyle(state_, run ? "color: #22c55e;" : "");
        stopBtn_->setEnabled(run);
    }

    static QString colorFor(const QString& l) {
        if (l.startsWith("[Slac]")) return "#8b9bff";
        if (l.contains("ERROR") || l.contains("FATAL") || l.contains("Exception") || l.startsWith("\tat ") ||
            l.startsWith("Caused by"))
            return "#ff7a7f";
        if (l.contains("WARN")) return "#f5c451";
        return "#cfd6e6";
    }

    bool shownToUser() const { return isVisible() && !window()->isMinimized(); }

    void flushPending() {
        if (!loaded_ || !shownToUser()) return;
        if (needsReload_) {
            needsReload_ = false;
            pending_.clear();
            view_->clear();
            addLines(GameLog::instance().lines(name()));
            return;
        }
        if (pending_.isEmpty()) return;
        const QStringList lines = std::move(pending_);
        pending_.clear();
        addLines(lines);
    }

    void addLines(const QStringList& lines) {
        if (lines.isEmpty()) return;
        const int skip = qMax<qsizetype>(0, lines.size() - view_->maximumBlockCount());
        QTextCursor c(view_->document());
        c.movePosition(QTextCursor::End);
        c.beginEditBlock();
        QTextCharFormat fmt;
        for (qsizetype i = skip; i < lines.size(); i++) {
            if (!view_->document()->isEmpty()) c.insertBlock();
            fmt.setForeground(QColor(colorFor(lines[i])));
            c.insertText(lines[i], fmt);
        }
        c.endEditBlock();
        scrollDown();
    }

    void scrollDown() {
        if (autoScroll_->isChecked()) view_->verticalScrollBar()->setValue(view_->verticalScrollBar()->maximum());
    }

    void share() {
        QString text = view_->toPlainText();
        if (text.trimmed().isEmpty()) {
            QMessageBox::information(this, T("Поделиться логом"), T("Лог пуст — сначала запустите игру."));
            return;
        }
        if (QMessageBox::question(this, T("Поделиться логом"),
                                  T("Лог будет загружен на сайт mclo.gs, и любой, у кого есть ссылка, сможет его "
                                    "прочитать. В логе может быть ваш ник и названия папок.\n\nЗагрузить?")) !=
            QMessageBox::Yes)
            return;
        for (const QString& home : {QDir::homePath(), QDir::toNativeSeparators(QDir::homePath())})
            text.replace(home, "~", Qt::CaseInsensitive);

        shareBtn_->setEnabled(false);
        shareBtn_->setText(T("Загрузка..."));
        auto url = std::make_shared<QString>();
        const std::string body = "content=" + urlEncode(text.toStdString());
        runAsync(
            this,
            [body, url]() {
                auto r = httpPost("https://api.mclo.gs/1/log", body, "application/x-www-form-urlencoded");
                json j = json::parse(r.body, nullptr, false);
                if (j.is_object() && j.value("success", false) && j.contains("url"))
                    *url = qs(j["url"].get<std::string>());
                else if (j.is_object() && j.contains("error"))
                    throw std::runtime_error("mclo.gs: " + j["error"].get<std::string>());
                else
                    throw std::runtime_error("mclo.gs: HTTP " + std::to_string(r.status));
            },
            [this, url](const QString& err) {
                shareBtn_->setEnabled(true);
                shareBtn_->setText(T("Поделиться"));
                if (!err.isEmpty()) {
                    QMessageBox::warning(this, T("Поделиться логом"), T("Не удалось загрузить лог: ") + err);
                    return;
                }
                QGuiApplication::clipboard()->setText(*url);
                QMessageBox box(QMessageBox::Information, T("Поделиться логом"),
                                T("Ссылка на лог скопирована в буфер обмена:") +
                                    QString("<br><a href=\"%1\">%1</a>").arg(url->toHtmlEscaped()),
                                QMessageBox::Ok, this);
                box.setTextFormat(Qt::RichText);
                box.setTextInteractionFlags(Qt::TextBrowserInteraction);
                auto* open = box.addButton(T("Открыть"), QMessageBox::ActionRole);
                box.exec();
                if (box.clickedButton() == open) QDesktopServices::openUrl(QUrl(*url));
            });
    }

    Launcher& L;
    Instance* inst_;
    bool loaded_ = false;
    QLabel* state_ = nullptr;
    QCheckBox* autoScroll_ = nullptr;
    QPushButton* stopBtn_ = nullptr;
    QPushButton* shareBtn_ = nullptr;
    QStringList pending_;
    bool needsReload_ = false;
    QPlainTextEdit* view_ = nullptr;
};

}

void openDataPacksWindow(QWidget* parent, Launcher& L, const Instance& inst, const fs::path& worldDir, const QString& worldName) {
    QDialog dlg(parent);
    dlg.setWindowTitle(T("Наборы данных — ") + worldName);
    dlg.setWindowModality(Qt::WindowModal);
    dlg.resize(980, 620);
    auto* v = new QVBoxLayout(&dlg);
    v->setContentsMargins(22, 18, 22, 16);
    v->setSpacing(10);
    v->addWidget(makeLabel(T("Наборы данных — ") + worldName, "h2"));
    Instance worldInst = inst;
    worldInst.contentRoot = worldDir;
    auto* page = new ContentPage(L, &worldInst, ContentType::DataPack);
    v->addWidget(page, 1);
    auto* bottom = new QHBoxLayout;
    bottom->addStretch();
    auto* close = new QPushButton(T("Закрыть"));
    close->setMinimumWidth(120);
    bottom->addWidget(close);
    v->addLayout(bottom);
    QObject::connect(close, &QPushButton::clicked, &dlg, &QDialog::accept);
    page->ensureLoaded();
    dlg.exec();
}

InstanceDialog::InstanceDialog(Launcher& launcher, const Instance& instance, QWidget* parent, int page)
    : QDialog(parent), L(launcher), inst_(instance) {
    resize(1060, 680);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowFlags(Qt::Window | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);
    setModal(false);
    setMinimumSize(880, 560);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(26, 22, 26, 20);
    root->setSpacing(14);
    title_ = makeLabel("", "title");
    info_ = makeLabel("", "muted");
    root->addWidget(title_);
    root->addWidget(info_);

    auto* body = new QHBoxLayout;
    body->setSpacing(18);
    nav_ = new QListWidget;
    nav_->setObjectName("nav");
    nav_->setFixedWidth(200);
    for (const QString& s : {T("Настройки сборки"), T("Версия"), T("Моды"), T("Ресурспаки"), T("Шейдеры"), T("Миры"), T("Сервера"), T("Конфиги модов"), T("Консоль")}) {
        auto* it = new QListWidgetItem(s, nav_);
        it->setSizeHint(QSize(0, 42));
    }
    body->addWidget(nav_);

    pages_ = new QStackedWidget;
    pages_->addWidget(buildGeneral());
    pages_->addWidget(buildVersion());
    pages_->addWidget(new ContentPage(L, &inst_, ContentType::Mod));
    pages_->addWidget(new ContentPage(L, &inst_, ContentType::ResourcePack));
    pages_->addWidget(new ContentPage(L, &inst_, ContentType::Shader));
    pages_->addWidget(new WorldsPage(L, &inst_));
    pages_->addWidget(new ServersPage(L, &inst_));
    pages_->addWidget(new ConfigPage(L, &inst_));
    pages_->addWidget(new ConsolePage(L, &inst_));
    body->addWidget(pages_, 1);
    root->addLayout(body, 1);

    auto* bottom = new QHBoxLayout;
    bottom->addStretch();
    auto* close = new QPushButton(T("Закрыть"));
    close->setMinimumWidth(120);
    bottom->addWidget(close);
    root->addLayout(bottom);

    connect(close, &QPushButton::clicked, this, &QWidget::close);
    connect(nav_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0) return;
        pages_->setCurrentIndex(row);
        if (auto* cp = dynamic_cast<ContentPage*>(pages_->currentWidget())) cp->ensureLoaded();
        if (auto* con = dynamic_cast<ConsolePage*>(pages_->currentWidget())) con->ensureLoaded();
        if (auto* cfg = dynamic_cast<ConfigPage*>(pages_->currentWidget())) cfg->ensureLoaded();
        if (auto* w = dynamic_cast<WorldsPage*>(pages_->currentWidget())) w->ensureLoaded();
        if (auto* s = dynamic_cast<ServersPage*>(pages_->currentWidget())) s->ensureLoaded();
        if (row == Version && !mcLoaded_) loadMcList();
    });
    updateHeader();
    nav_->setCurrentRow(qBound(0, page, PageCount - 1));
}

QString InstanceDialog::currentName() const { return qs(inst_.name); }

void InstanceDialog::updateHeader() {
    setWindowTitle(T("Сборка — ") + qs(inst_.name));
    title_->setText(qs(inst_.name));
    QString info = "Minecraft " + qs(inst_.mcVersion) + QStringLiteral("  •  ") + loaderName(inst_.loader);
    if (!inst_.loaderVersion.empty()) info += " " + qs(inst_.loaderVersion);
    info_->setText(info);
}

QWidget* InstanceDialog::buildGeneral() {
    auto* page = new QWidget;
    auto* outer = new QVBoxLayout(page);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* form = new QWidget;
    form->setMaximumWidth(560);
    auto* v = new QVBoxLayout(form);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    v->addWidget(makeLabel(T("Настройки сборки"), "h2"));
    v->addSpacing(4);

    v->addWidget(makeLabel(T("Название"), "muted"));
    name_ = new QLineEdit(qs(inst_.name));
    v->addWidget(name_);

    v->addWidget(makeLabel(T("Группа"), "muted"));
    group_ = new QComboBox;
    group_->setEditable(true);
    group_->addItem(T("Без группы"));
    QStringList groups;
    for (auto& in : L.listInstances()) {
        const QString g = qs(in.group);
        if (!g.isEmpty() && !groups.contains(g)) groups << g;
    }
    groups.sort(Qt::CaseInsensitive);
    group_->addItems(groups);
    group_->setCurrentText(inst_.group.empty() ? QString(T("Без группы")) : qs(inst_.group));
    v->addWidget(group_);

    v->addWidget(makeLabel(T("Выделенная память"), "muted"));
    memory_ = new QSpinBox;
    memory_->setRange(512, 65536);
    memory_->setSingleStep(256);
    memory_->setSuffix(T(" МБ"));
    memory_->setValue(inst_.memoryMb);
    v->addWidget(memory_);

    v->addWidget(makeLabel(T("Дополнительные аргументы JVM"), "muted"));
    jvm_ = new QLineEdit(qs(inst_.extraJvmArgs));
    jvm_->setPlaceholderText(T("например: -XX:+UseG1GC"));
    v->addWidget(jvm_);

    v->addWidget(makeLabel("Java", "muted"));
    auto* javaRow = new QHBoxLayout;
    java_ = new QLineEdit(qs(inst_.javaPath));
    java_->setPlaceholderText(T("Как в настройках лаунчера (по умолчанию — автоматически)"));
    java_->setClearButtonEnabled(true);
    auto* browse = new QPushButton(T("Обзор..."));
    auto* pick = new QPushButton(T("Выбрать Java..."));
    javaRow->addWidget(java_, 1);
    javaRow->addWidget(browse);
    javaRow->addWidget(pick);
    v->addLayout(javaRow);
    const int need = L.requiredJavaMajor(inst_);
    auto* javaHint = makeLabel(need > 0 ? QString(T("Этой версии Minecraft нужна Java %1. Если поле пустое, лаунчер подберёт и при необходимости скачает её сам.")).arg(need)
                                        : QString(T("Если поле пустое, лаунчер сам подберёт и скачает нужную Java.")),
                               "small");
    javaHint->setWordWrap(true);
    v->addWidget(javaHint);
    v->addSpacing(6);
    openConsole_ = new QCheckBox(T("Открывать консоль при запуске игры"));
    openConsole_->setChecked(inst_.openConsole);
    v->addWidget(openConsole_);
    connect(openConsole_, &QCheckBox::toggled, this, [this](bool on) {
        Instance cur = inst_;
        cur.openConsole = on;
        try {
            L.updateInstance(cur);
            inst_.openConsole = on;
            emit changed(qs(inst_.name), qs(inst_.name));
        } catch (const std::exception& e) {
            QMessageBox::critical(this, T("Настройки сборки"), qs(e.what()));
        }
    });
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, T("Выберите java"), QString(), T("Java (java.exe javaw.exe java);;Все файлы (*)"));
        if (!f.isEmpty()) java_->setText(f);
    });
    connect(pick, &QPushButton::clicked, this, [this, need] {
        JavaDialog dlg(L, true, this, need);
        dlg.setWindowModality(Qt::WindowModal);
        if (dlg.exec() == QDialog::Accepted && !dlg.selectedPath().isEmpty()) java_->setText(dlg.selectedPath());
    });
    v->addSpacing(8);
    v->addWidget(makeLabel(T("Папка: ") + qpath(inst_.dir), "small"));
    v->addSpacing(8);

    auto* row = new QHBoxLayout;
    auto* save = new QPushButton(T("Сохранить"));
    save->setProperty("variant", "primary");
    save->setMinimumWidth(140);
    genStatus_ = makeLabel("", "small");
    row->addWidget(save);
    row->addWidget(genStatus_, 1);
    v->addLayout(row);

    outer->addWidget(form);
    outer->addStretch();
    connect(save, &QPushButton::clicked, this, [this] { saveGeneral(); });
    return page;
}

void InstanceDialog::saveGeneral() {
    const QString name = name_->text().trimmed();
    if (name.isEmpty() || name.contains(QRegularExpression("[\\\\/:*?\"<>|]")) || name.endsWith('.')) {
        QMessageBox::warning(this, T("Настройки сборки"),
                             T("Название не должно быть пустым и содержать символы  \\ / : * ? \" < > |"));
        return;
    }
    QString group = group_->currentText().trimmed();
    if (group == T("Без группы")) group.clear();

    Instance next = inst_;
    next.name = ss(name);
    next.group = ss(group);
    next.memoryMb = memory_->value();
    next.extraJvmArgs = ss(jvm_->text().trimmed());
    next.javaPath = ss(java_->text().trimmed());
    next.openConsole = openConsole_->isChecked();
    const QString oldName = qs(inst_.name);
    try {
        L.updateInstance(next);
    } catch (const std::exception& e) {
        QMessageBox::critical(this, T("Настройки сборки"), qs(e.what()));
        return;
    }
    inst_ = next;
    updateHeader();
    genStatus_->setText(T("Сохранено"));
    emit changed(oldName, qs(inst_.name));
}

void InstanceDialog::showPage(int page) { nav_->setCurrentRow(qBound(0, page, PageCount - 1)); }

void InstanceDialog::closeEvent(QCloseEvent* e) {
    emit changed(qs(inst_.name), qs(inst_.name));
    QDialog::closeEvent(e);
}
int InstanceDialog::currentPage() const { return nav_->currentRow(); }

QWidget* InstanceDialog::buildVersion() {
    auto* page = new QWidget;
    auto* outer = new QVBoxLayout(page);
    outer->setContentsMargins(0, 0, 0, 0);
    verForm_ = new QWidget;
    verForm_->setMaximumWidth(560);
    auto* v = new QVBoxLayout(verForm_);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    v->addWidget(makeLabel(T("Версия"), "h2"));
    v->addSpacing(4);

    v->addWidget(makeLabel(T("Версия Minecraft"), "muted"));
    auto* mcRow = new QHBoxLayout;
    mcBox_ = new QComboBox;
    mcBox_->setMaxVisibleItems(20);
    snapshots_ = new QCheckBox(T("Снапшоты и старые версии"));
    mcRow->addWidget(mcBox_, 1);
    mcRow->addWidget(snapshots_);
    v->addLayout(mcRow);

    v->addWidget(makeLabel(T("Загрузчик модов"), "muted"));
    loaderBox_ = new QComboBox;
    loaderBox_->addItem(T("Без загрузчика (ванилла)"), "vanilla");
    loaderBox_->addItem("Fabric", "fabric");
    loaderBox_->addItem("Forge", "forge");
    loaderBox_->addItem("NeoForge", "neoforge");
    loaderBox_->addItem("Quilt", "quilt");
    loaderBox_->setCurrentIndex(qMax(0, loaderBox_->findData(qs(inst_.loader))));
    v->addWidget(loaderBox_);

    lvLabel_ = makeLabel(T("Версия загрузчика"), "muted");
    v->addWidget(lvLabel_);
    lvBox_ = new QComboBox;
    lvBox_->setMaxVisibleItems(20);
    v->addWidget(lvBox_);

    auto* hint = makeLabel(T("Нужные файлы скачаются сразу. Моды, собранные под другую версию, могут перестать работать, "
                             "а мир, открытый в новой версии, может не открыться в старой — сделайте копию сборки, если она важна."),
                           "small");
    hint->setWordWrap(true);
    v->addSpacing(4);
    v->addWidget(hint);
    v->addSpacing(8);

    auto* row = new QHBoxLayout;
    verApply_ = new QPushButton(T("Применить"));
    verApply_->setProperty("variant", "primary");
    verApply_->setMinimumWidth(140);
    verStatus_ = makeLabel("", "small");
    verStatus_->setWordWrap(true);
    row->addWidget(verApply_);
    row->addWidget(verStatus_, 1);
    v->addLayout(row);

    outer->addWidget(verForm_);
    outer->addStretch();

    const bool modded = inst_.loader != "vanilla";
    lvLabel_->setVisible(modded);
    lvBox_->setVisible(modded);

    connect(snapshots_, &QCheckBox::toggled, this, [this] { fillMcList(); });
    connect(mcBox_, &QComboBox::currentIndexChanged, this, [this] { loadLoaderList(); });
    connect(loaderBox_, &QComboBox::currentIndexChanged, this, [this] { loadLoaderList(); });
    connect(verApply_, &QPushButton::clicked, this, [this] { applyVersion(); });
    return page;
}

void InstanceDialog::loadMcList() {
    mcLoaded_ = true;
    verStatus_->setText(T("Загружаю список версий..."));
    verApply_->setEnabled(false);
    auto res = std::make_shared<std::vector<McVersion>>();
    const fs::path cache = L.root / "version_manifest_v2.json";
    runAsync(
        this, [res, cache]() { *res = fetchMcVersions(cache); },
        [this, res](const QString& err) {
            if (!err.isEmpty()) {
                mcLoaded_ = false;
                verStatus_->setText(err);
                return;
            }
            verStatus_->clear();
            verApply_->setEnabled(true);
            mcAll_ = *res;
            snapshots_->blockSignals(true);
            for (const auto& m : mcAll_)
                if (m.id == inst_.mcVersion && m.type != "release") snapshots_->setChecked(true);
            snapshots_->blockSignals(false);
            fillMcList();
        });
}

void InstanceDialog::fillMcList() {
    const QString prev = mcBox_->count() > 0 ? mcBox_->currentData().toString() : qs(inst_.mcVersion);
    mcBox_->blockSignals(true);
    mcBox_->clear();
    for (const auto& m : mcAll_) {
        if (m.type != "release" && !snapshots_->isChecked()) continue;
        QString text = qs(m.id);
        if (m.id == inst_.mcVersion) text += T("  (текущая)");
        mcBox_->addItem(text, qs(m.id));
    }
    mcBox_->setCurrentIndex(qMax(0, mcBox_->findData(prev)));
    mcBox_->blockSignals(false);
    loadLoaderList();
}

void InstanceDialog::loadLoaderList() {
    const QString loader = loaderBox_->currentData().toString();
    const QString mc = mcBox_->currentData().toString();
    const bool modded = loader != "vanilla";
    lvLabel_->setVisible(modded);
    lvBox_->setVisible(modded);
    const int token = ++lvToken_;
    lvBox_->clear();
    if (!modded || mc.isEmpty()) return;

    lvBox_->setEnabled(false);
    lvBox_->addItem(T("Загружаю версии загрузчика..."));
    auto res = std::make_shared<std::vector<LoaderVersion>>();
    runAsync(
        this, [res, loader, mc]() { *res = fetchLoaderVersions(ss(loader), ss(mc)); },
        [this, res, token, loader, mc](const QString& err) {
            if (token != lvToken_) return;
            lvBox_->clear();
            if (!err.isEmpty() || res->empty()) {
                lvBox_->addItem(err.isEmpty()
                                    ? QString(T("Для Minecraft %1 нет версий загрузчика %2."))
                                          .arg(mc, loaderName(ss(loader)))
                                    : err);
                return;
            }
            lvBox_->setEnabled(true);
            int select = -1, firstStable = -1;
            for (const auto& lv : *res) {
                const QString ver = qs(lv.version);
                QString text = ver + QStringLiteral("  —  ") + (lv.stable ? T("Стабильная") : T("Нестабильная"));
                if (loader == qs(inst_.loader) && mc == qs(inst_.mcVersion) && lv.version == inst_.loaderVersion) {
                    text += T("  (текущая)");
                    select = lvBox_->count();
                }
                if (firstStable < 0 && lv.stable) firstStable = lvBox_->count();
                lvBox_->addItem(text, ver);
            }
            lvBox_->setCurrentIndex(select >= 0 ? select : qMax(0, firstStable));
        });
}

void InstanceDialog::applyVersion() {
    if (changingVersion_) return;
    const QString mc = mcBox_->currentData().toString();
    const QString loader = loaderBox_->currentData().toString();
    const QString lv = loader == "vanilla" ? QString() : lvBox_->currentData().toString();
    if (mc.isEmpty()) {
        verStatus_->setText(T("Выберите версию Minecraft."));
        return;
    }
    if (loader != "vanilla" && lv.isEmpty()) {
        verStatus_->setText(T("Выберите версию загрузчика модов."));
        return;
    }
    if (mc == qs(inst_.mcVersion) && loader == qs(inst_.loader) && lv == qs(inst_.loaderVersion)) {
        verStatus_->setText(T("Эта версия уже установлена."));
        return;
    }
    if (GameLog::instance().isRunning(qs(inst_.name))) {
        QMessageBox::warning(this, T("Версия"), T("Сначала закройте игру."));
        return;
    }

    QString target = "Minecraft " + mc + QStringLiteral("  •  ") + loaderName(ss(loader));
    if (!lv.isEmpty()) target += " " + lv;
    if (QMessageBox::question(this, T("Версия"), QString(T("Перейти на %1?")).arg(target),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) != QMessageBox::Yes)
        return;

    changingVersion_ = true;
    verForm_->setEnabled(false);
    verStatus_->setText(T("Скачиваю версию..."));
    const Instance base = inst_;
    auto res = std::make_shared<Instance>();
    Launcher* launcher = &L;
    runAsync(
        this, [launcher, res, base, mc, loader, lv]() { *res = launcher->prepareVersion(base, ss(mc), ss(loader), ss(lv)); },
        [this, res](const QString& err) {
            changingVersion_ = false;
            verForm_->setEnabled(true);
            if (err == QString::fromUtf8(kCancelled)) {
                verStatus_->setText(T("Загрузка отменена, версия не изменилась"));
                return;
            }
            if (!err.isEmpty()) {
                verStatus_->setText(T("Ошибка"));
                QMessageBox::critical(this, T("Версия"), err);
                return;
            }
            Instance next = inst_;
            next.mcVersion = res->mcVersion;
            next.loader = res->loader;
            next.loaderVersion = res->loaderVersion;
            next.versionId = res->versionId;
            try {
                L.updateInstance(next);
            } catch (const std::exception& e) {
                QMessageBox::critical(this, T("Версия"), qs(e.what()));
                return;
            }
            inst_ = next;
            updateHeader();
            verStatus_->setText(T("Версия изменена"));
            fillMcList();
            emit changed(qs(inst_.name), qs(inst_.name));
        });
}
