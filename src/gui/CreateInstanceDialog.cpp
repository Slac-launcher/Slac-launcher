#include "CreateInstanceDialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QRegularExpression>
#include <QPushButton>
#include <QRadioButton>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <memory>

#include "Async.h"
#include "Common.h"
#include "modpack.hpp"
#include "ProgressDialog.h"

namespace {
enum LoaderId { L_None = 0, L_NeoForge = 1, L_Forge = 2, L_Fabric = 3, L_Quilt = 4 };

QString typeLabel(const std::string& t) {
    if (t == "release") return T("Релиз");
    if (t == "snapshot") return T("Снапшот");
    if (t == "old_beta") return T("Бета");
    if (t == "old_alpha") return T("Альфа");
    return qs(t);
}

QString dateLabel(const std::string& iso) {
    const QDate d = QDate::fromString(qs(iso).left(10), Qt::ISODate);
    return d.isValid() ? d.toString("dd.MM.yyyy") : QString();
}
}

CreateInstanceDialog::CreateInstanceDialog(Launcher& launcher, QWidget* parent)
    : QDialog(parent), L(launcher) {
    setWindowTitle(T("Новая сборка"));
    resize(940, 740);
    setMinimumSize(820, 640);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(26, 22, 26, 20);
    outer->setSpacing(12);

    auto* tabs = new QHBoxLayout;
    tabs->setSpacing(6);
    auto* tabNew = new QPushButton(T("Новая сборка"));
    auto* tabImport = new QPushButton(T("Импорт"));
    auto* tabGroup = new QButtonGroup(this);
    int tabId = 0;
    for (auto* b : {tabNew, tabImport}) {
        b->setProperty("variant", "tab");
        b->setCheckable(true);
        b->setMinimumHeight(36);
        b->setMinimumWidth(150);
        tabGroup->addButton(b, tabId++);
        tabs->addWidget(b);
    }
    tabs->addStretch();
    tabNew->setChecked(true);
    outer->addLayout(tabs);
    modeStack_ = new QStackedWidget;

    content_ = new QWidget;
    auto* root = new QVBoxLayout(content_);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);

    auto* form = new QGridLayout;
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(10);
    nameEdit_ = new QLineEdit;
    nameEdit_->setPlaceholderText(T("Название сборки"));
    groupBox_ = new QComboBox;
    groupBox_->setEditable(true);
    groupBox_->addItem(T("Без группы"));
    QStringList groups;
    for (auto& in : L.listInstances()) {
        const QString g = qs(in.group);
        if (!g.isEmpty() && !groups.contains(g)) groups << g;
    }
    groups.sort(Qt::CaseInsensitive);
    groupBox_->addItems(groups);
    form->addWidget(makeLabel(T("Имя:"), "muted"), 0, 0);
    form->addWidget(nameEdit_, 0, 1);
    form->addWidget(makeLabel(T("Группа:"), "muted"), 1, 0);
    form->addWidget(groupBox_, 1, 1);
    form->setColumnStretch(1, 1);
    root->addLayout(form);
    root->addWidget(makeSeparator());

    root->addWidget(makeLabel(T("Версия Minecraft"), "h2"));
    auto* mid = new QHBoxLayout;
    mid->setSpacing(16);

    auto* leftCol = new QVBoxLayout;
    verTree_ = new QTreeWidget;
    verTree_->setColumnCount(3);
    verTree_->setHeaderLabels({T("Версия"), T("Выпущено"), T("Тип")});
    verTree_->setRootIsDecorated(false);
    verTree_->setUniformRowHeights(true);
    verTree_->header()->setStretchLastSection(false);
    verTree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    verTree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    verTree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    verSearch_ = new QLineEdit;
    verSearch_->setPlaceholderText(T("Поиск"));
    verSearch_->setClearButtonEnabled(true);
    leftCol->addWidget(verTree_, 1);
    leftCol->addWidget(verSearch_);
    mid->addLayout(leftCol, 1);

    auto* rightCol = new QVBoxLayout;
    rightCol->setSpacing(4);
    rightCol->addWidget(makeLabel(T("Показывать"), "muted"));
    fRelease_ = new QCheckBox(T("Релизы"));
    fRelease_->setChecked(true);
    fSnapshot_ = new QCheckBox(T("Снапшоты"));
    fBeta_ = new QCheckBox(T("Беты"));
    fAlpha_ = new QCheckBox(T("Альфы"));
    rightCol->addWidget(fRelease_);
    rightCol->addWidget(fSnapshot_);
    rightCol->addWidget(fBeta_);
    rightCol->addWidget(fAlpha_);
    rightCol->addStretch();
    auto* refreshVer = new QPushButton(T("Обновить"));
    rightCol->addWidget(refreshVer);
    auto* rightWrap = new QWidget;
    rightWrap->setLayout(rightCol);
    rightWrap->setFixedWidth(150);
    mid->addWidget(rightWrap);
    root->addLayout(mid, 3);
    root->addWidget(makeSeparator());

    auto* low = new QHBoxLayout;
    low->setSpacing(16);
    auto* lowLeft = new QVBoxLayout;

    loaderStack_ = new QStackedWidget;
    auto* ph = new QWidget;
    ph->setObjectName("panel");
    auto* phl = new QVBoxLayout(ph);
    loaderMsg_ = makeLabel(T("Не выбран загрузчик модов."), "placeholder");
    loaderMsg_->setAlignment(Qt::AlignCenter);
    loaderMsg_->setWordWrap(true);
    phl->addStretch();
    phl->addWidget(loaderMsg_, 0, Qt::AlignCenter);
    phl->addStretch();
    loaderStack_->addWidget(ph);
    loaderTree_ = new QTreeWidget;
    loaderTree_->setColumnCount(2);
    loaderTree_->setHeaderLabels({T("Версия загрузчика"), T("Тип")});
    loaderTree_->setRootIsDecorated(false);
    loaderTree_->setUniformRowHeights(true);
    loaderTree_->header()->setStretchLastSection(false);
    loaderTree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    loaderTree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    loaderStack_->addWidget(loaderTree_);
    loaderSearch_ = new QLineEdit;
    loaderSearch_->setPlaceholderText(T("Поиск"));
    loaderSearch_->setClearButtonEnabled(true);
    lowLeft->addWidget(loaderStack_, 1);
    lowLeft->addWidget(loaderSearch_);
    low->addLayout(lowLeft, 1);

    auto* lowRight = new QVBoxLayout;
    lowRight->setSpacing(4);
    lowRight->addWidget(makeLabel(T("Загрузчик модов"), "muted"));
    loaderGroup_ = new QButtonGroup(this);
    struct Item { const char* text; int id; bool enabled; };
    const Item items[] = {{tl("Нет"), L_None, true},   {"NeoForge", L_NeoForge, true}, {"Forge", L_Forge, true},
                          {"Fabric", L_Fabric, true}, {"Quilt", L_Quilt, true}};
    for (const auto& it : items) {
        auto* rb = new QRadioButton(QString::fromUtf8(it.text));
        rb->setEnabled(it.enabled);
        if (!it.enabled) rb->setToolTip(T("Пока не поддерживается"));
        if (it.id == L_None) rb->setChecked(true);
        loaderGroup_->addButton(rb, it.id);
        lowRight->addWidget(rb);
    }
    lowRight->addStretch();
    auto* refreshLoader = new QPushButton(T("Обновить"));
    lowRight->addWidget(refreshLoader);
    auto* lowRightWrap = new QWidget;
    lowRightWrap->setLayout(lowRight);
    lowRightWrap->setFixedWidth(150);
    low->addWidget(lowRightWrap);
    root->addLayout(low, 2);

    modeStack_->addWidget(content_);
    modeStack_->addWidget(buildImportPage());
    outer->addWidget(modeStack_, 1);
    tabGroup_ = tabGroup;
    connect(tabGroup, &QButtonGroup::idClicked, this, [this](int id) { setMode(id); });

    auto* bottom = new QHBoxLayout;
    statusLabel_ = makeLabel("", "small");
    progress_ = new QProgressBar;
    progress_->setRange(0, 0);
    progress_->setTextVisible(false);
    progress_->setFixedWidth(180);
    progress_->hide();
    auto* cancelBtn = new QPushButton(T("Отмена"));
    okBtn_ = new QPushButton(T("Создать"));
    okBtn_->setProperty("variant", "primary");
    okBtn_->setMinimumWidth(120);
    okBtn_->setDefault(true);
    bottom->addWidget(statusLabel_, 1);
    bottom->addWidget(progress_);
    bottom->addWidget(cancelBtn);
    bottom->addWidget(okBtn_);
    outer->addLayout(bottom);

    connect(nameEdit_, &QLineEdit::textEdited, this, [this] { nameEdited_ = true; });
    connect(verTree_, &QTreeWidget::currentItemChanged, this, [this] { onVersionChanged(); });
    connect(verSearch_, &QLineEdit::textChanged, this, [this] { fillVersions(); });
    for (auto* cb : {fRelease_, fSnapshot_, fBeta_, fAlpha_})
        connect(cb, &QCheckBox::toggled, this, [this] { fillVersions(); });
    connect(refreshVer, &QPushButton::clicked, this, [this] { loadMcVersions(); });
    connect(loaderGroup_, &QButtonGroup::idToggled, this, [this](int, bool on) {
        if (on) onLoaderChanged();
    });
    connect(loaderSearch_, &QLineEdit::textChanged, this, [this] { fillLoaderVersions(); });
    connect(refreshLoader, &QPushButton::clicked, this, [this] { loadLoaderVersions(); });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn_, &QPushButton::clicked, this, [this] { submit(); });

    loadMcVersions();
}

QString CreateInstanceDialog::selectedMc() const {
    auto* it = verTree_->currentItem();
    return it ? it->data(0, Qt::UserRole).toString() : QString();
}

QString CreateInstanceDialog::selectedLoader() const {
    switch (loaderGroup_->checkedId()) {
        case L_Fabric: return "fabric";
        case L_Quilt: return "quilt";
        case L_Forge: return "forge";
        case L_NeoForge: return "neoforge";
        default: return QString();
    }
}

QString CreateInstanceDialog::selectedLoaderVersion() const {
    auto* it = loaderTree_->currentItem();
    return it ? it->data(0, Qt::UserRole).toString() : QString();
}

void CreateInstanceDialog::setBusy(bool busy, const QString& text) {
    content_->setEnabled(!busy);
    okBtn_->setEnabled(!busy);
    progress_->setVisible(busy);
    statusLabel_->setText(text);
}

void CreateInstanceDialog::loadMcVersions() {
    setBusy(true, T("Загружаю список версий..."));
    auto res = std::make_shared<std::vector<McVersion>>();
    const fs::path cache = L.root / "version_manifest_v2.json";
    runAsync(
        this, [res, cache]() { *res = fetchMcVersions(cache); },
        [this, res](const QString& err) {
            setBusy(false);
            if (!err.isEmpty()) {
                statusLabel_->setText(err);
                return;
            }
            all_ = *res;
            latestRelease_.clear();
            for (auto& v : all_)
                if (v.type == "release") {
                    latestRelease_ = qs(v.id);
                    break;
                }
            fillVersions();
        });
}

void CreateInstanceDialog::fillVersions() {
    const QString prev = selectedMc();
    const QString q = verSearch_->text().trimmed();

    verTree_->blockSignals(true);
    verTree_->clear();
    QTreeWidgetItem* toSelect = nullptr;
    QTreeWidgetItem* latest = nullptr;
    for (const auto& v : all_) {
        const bool show = (v.type == "release" && fRelease_->isChecked()) ||
                          (v.type == "snapshot" && fSnapshot_->isChecked()) ||
                          (v.type == "old_beta" && fBeta_->isChecked()) ||
                          (v.type == "old_alpha" && fAlpha_->isChecked());
        if (!show) continue;
        const QString id = qs(v.id);
        if (!q.isEmpty() && !id.contains(q, Qt::CaseInsensitive)) continue;

        auto* it = new QTreeWidgetItem(verTree_);
        it->setData(0, Qt::UserRole, id);
        it->setText(0, (id == latestRelease_ ? QStringLiteral("★ ") : QString()) + id);
        it->setText(1, dateLabel(v.releaseTime));
        it->setText(2, typeLabel(v.type));
        if (id == prev) toSelect = it;
        if (id == latestRelease_) latest = it;
    }
    verTree_->blockSignals(false);

    if (!toSelect && prev.isEmpty()) toSelect = latest ? latest : verTree_->topLevelItem(0);
    if (toSelect) {
        verTree_->setCurrentItem(toSelect);
        verTree_->scrollToItem(toSelect, QAbstractItemView::PositionAtCenter);
    } else {
        onVersionChanged();
    }
}

void CreateInstanceDialog::onVersionChanged() {
    const QString mc = selectedMc();
    if (!nameEdited_ && !mc.isEmpty()) nameEdit_->setText(mc);
    if (!selectedLoader().isEmpty()) loadLoaderVersions();
}

void CreateInstanceDialog::onLoaderChanged() {
    if (selectedLoader().isEmpty()) {
        loaderMsg_->setText(T("Не выбран загрузчик модов."));
        loaderStack_->setCurrentIndex(0);
        return;
    }
    loadLoaderVersions();
}

void CreateInstanceDialog::loadLoaderVersions() {
    const QString loader = selectedLoader();
    const QString mc = selectedMc();
    if (loader.isEmpty() || mc.isEmpty()) return;

    const int token = ++loaderToken_;
    loaderVersions_.clear();
    loaderTree_->clear();
    loaderMsg_->setText(T("Загружаю версии загрузчика..."));
    loaderStack_->setCurrentIndex(0);

    auto res = std::make_shared<std::vector<LoaderVersion>>();
    runAsync(
        this, [res, loader, mc]() { *res = fetchLoaderVersions(ss(loader), ss(mc)); },
        [this, res, token, loader, mc](const QString& err) {
            if (token != loaderToken_) return;
            if (!err.isEmpty()) {
                loaderMsg_->setText(err);
                return;
            }
            if (res->empty()) {
                loaderMsg_->setText(QString(T("Для Minecraft %1 нет версий загрузчика %2."))
                                        .arg(mc, loaderName(ss(loader))));
                return;
            }
            loaderVersions_ = *res;
            fillLoaderVersions();
        });
}

void CreateInstanceDialog::fillLoaderVersions() {
    if (loaderVersions_.empty() || selectedLoader().isEmpty()) return;
    const QString prev = selectedLoaderVersion();
    const QString q = loaderSearch_->text().trimmed();

    loaderTree_->clear();
    QTreeWidgetItem* toSelect = nullptr;
    QTreeWidgetItem* firstStable = nullptr;
    for (const auto& v : loaderVersions_) {
        const QString ver = qs(v.version);
        if (!q.isEmpty() && !ver.contains(q, Qt::CaseInsensitive)) continue;
        auto* it = new QTreeWidgetItem(loaderTree_);
        it->setData(0, Qt::UserRole, ver);
        it->setText(0, ver);
        it->setText(1, v.stable ? T("Стабильная") : T("Нестабильная"));
        if (ver == prev) toSelect = it;
        if (!firstStable && v.stable) firstStable = it;
    }
    if (!toSelect) toSelect = firstStable ? firstStable : loaderTree_->topLevelItem(0);
    if (toSelect) loaderTree_->setCurrentItem(toSelect);
    loaderStack_->setCurrentIndex(1);
}

void CreateInstanceDialog::submit() {
    if (modeStack_->currentIndex() == 1) {
        submitImport();
        return;
    }
    const QString name = nameEdit_->text().trimmed();
    const QString mc = selectedMc();
    const QString loader = selectedLoader();
    const QString lv = selectedLoaderVersion();
    QString group = groupBox_->currentText().trimmed();
    if (group == T("Без группы")) group.clear();

    if (name.isEmpty()) {
        QMessageBox::warning(this, T("Новая сборка"), T("Введите название сборки."));
        return;
    }
    if (name.contains(QRegularExpression("[\\\\/:*?\"<>|]")) || name.endsWith('.')) {
        QMessageBox::warning(this, T("Новая сборка"),
                             T("В названии нельзя использовать символы  \\ / : * ? \" < > |"));
        return;
    }
    if (mc.isEmpty()) {
        QMessageBox::warning(this, T("Новая сборка"), T("Выберите версию Minecraft."));
        return;
    }
    if (!loader.isEmpty() && lv.isEmpty()) {
        QMessageBox::warning(this, T("Новая сборка"), T("Выберите версию загрузчика модов."));
        return;
    }

    installing_ = true;
    setBusy(true, T("Создаю сборку и скачиваю версию..."));
    runAsync(
        this,
        [this, name, mc, loader, lv, group]() {
            L.createAndInstall(ss(name), ss(mc), loader.isEmpty() ? "vanilla" : ss(loader), ss(lv),
                               ss(group));
        },
        [this, name](const QString& err) {
            installing_ = false;
            setBusy(false);
            if (err == QString::fromUtf8(kCancelled)) {
                statusLabel_->setText(T("Загрузка отменена, сборка не создана"));
                return;
            }
            if (!err.isEmpty()) {
                statusLabel_->setText(T("Ошибка"));
                QMessageBox::critical(this, T("Новая сборка"), err);
                return;
            }
            created_ = name;
            accept();
        });
}

void CreateInstanceDialog::reject() {
    if (installing_) {
        L.cancelDownload();
        *importCancel_ = true;
        statusLabel_->setText(T("Отменяю..."));
        return;
    }
    QDialog::reject();
}

QWidget* CreateInstanceDialog::buildImportPage() {
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    auto* hint = makeLabel(T("Выберите файл сборки: Modrinth (.mrpack), CurseForge (.zip) или Slac Launcher (.slacpack). "
                             "Лаунчер сам поставит нужную версию Minecraft и загрузчик и скачает моды."),
                           "muted");
    hint->setWordWrap(true);
    v->addWidget(hint);
    v->addSpacing(6);

    v->addWidget(makeLabel(T("Файл сборки"), "muted"));
    auto* row = new QHBoxLayout;
    importPath_ = new QLineEdit;
    importPath_->setPlaceholderText(T("Путь к файлу .mrpack, .zip или .slacpack"));
    auto* browse = new QPushButton(T("Обзор..."));
    row->addWidget(importPath_, 1);
    row->addWidget(browse);
    v->addLayout(row);

    importInfo_ = makeLabel("", "small");
    importInfo_->setWordWrap(true);
    v->addWidget(importInfo_);
    v->addSpacing(6);

    v->addWidget(makeLabel(T("Название сборки"), "muted"));
    importName_ = new QLineEdit;
    importName_->setPlaceholderText(T("Название сборки"));
    v->addWidget(importName_);
    v->addStretch();

    connect(browse, &QPushButton::clicked, this, [this] {
        const QString start = importPath_->text().isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                                                            : QFileInfo(importPath_->text()).absolutePath();
        const QString f = QFileDialog::getOpenFileName(
            this, T("Файл сборки"), start,
            T("Сборки (*.mrpack *.zip *.slacpack);;Modrinth (*.mrpack);;CurseForge (*.zip);;Slac Launcher (*.slacpack);;Все файлы (*)"));
        if (f.isEmpty()) return;
        importPath_->setText(QDir::toNativeSeparators(f));
        readImportFile();
    });
    connect(importPath_, &QLineEdit::editingFinished, this, [this] { readImportFile(); });
    connect(importName_, &QLineEdit::textEdited, this, [this] { importNameEdited_ = true; });
    return page;
}

void CreateInstanceDialog::readImportFile() {
    const QString path = importPath_->text().trimmed();
    if (path.isEmpty()) {
        importInfo_->clear();
        return;
    }
    try {
        const PackInfo info = readPackInfo(fs::path(path.toStdWString()));
        const QString fmt = info.format == PackFormat::Modrinth   ? QStringLiteral("Modrinth")
                            : info.format == PackFormat::CurseForge ? QStringLiteral("CurseForge")
                                                                    : QStringLiteral("Slac Launcher");
        QString text = fmt + QStringLiteral("  •  Minecraft ") + qs(info.mcVersion) + QStringLiteral("  •  ") + loaderName(info.loader);
        if (!info.loaderVersion.empty()) text += " " + qs(info.loaderVersion);
        if (!info.version.empty()) text += QStringLiteral("  •  ") + T("версия ") + qs(info.version);
        setThemedStyle(importInfo_, "");
        importInfo_->setText(text);
        if (!importNameEdited_ || importName_->text().trimmed().isEmpty())
            importName_->setText(info.name.empty() ? QFileInfo(path).completeBaseName() : qs(info.name));
    } catch (const std::exception& e) {
        setThemedStyle(importInfo_, "color: #ff6b70;");
        importInfo_->setText(qs(e.what()));
    }
}

void CreateInstanceDialog::submitImport() {
    const QString path = importPath_->text().trimmed();
    const QString name = importName_->text().trimmed();
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        QMessageBox::warning(this, T("Импорт сборки"), T("Выберите файл сборки."));
        return;
    }
    if (name.isEmpty() || name.contains(QRegularExpression("[\\/:*?\"<>|]")) || name.endsWith('.')) {
        QMessageBox::warning(this, T("Импорт сборки"),
                             T("Название не должно быть пустым и содержать символы  \\ / : * ? \" < > |"));
        return;
    }
    for (auto& in : L.listInstances())
        if (qs(in.name).compare(name, Qt::CaseInsensitive) == 0) {
            QMessageBox::warning(this, T("Импорт сборки"), T("Сборка с таким названием уже есть — выберите другое."));
            return;
        }

    installing_ = true;
    *importCancel_ = false;
    setBusy(true, T("Импортирую сборку..."));
    modeStack_->setEnabled(false);
    QPointer<CreateInstanceDialog> self(this);
    auto post = [self](const std::string& msg) {
        const QString q = qs(msg);
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, q] {
                if (self) self->statusLabel_->setText(q);
            },
            Qt::QueuedConnection);
    };
    auto res = std::make_shared<PackImportResult>();
    auto cancel = importCancel_;
    QPointer<ProgressDialog> progressDlg = new ProgressDialog(this);
    progressDlg->setTitle(T("Импорт сборки"));
    connect(progressDlg, &ProgressDialog::cancelRequested, this, [this] {
        *importCancel_ = true;
        L.cancelDownload();
    });
    progressDlg->show();
    auto onProgress = [progressDlg](long long done, long long total, const std::string& stage) {
        const QString q = qs(stage);
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [progressDlg, done, total, q] {
                if (progressDlg) progressDlg->setProgress(done, total, q);
            },
            Qt::QueuedConnection);
    };
    const ModApi api{L.curseforgeKey()};
    const fs::path file(path.toStdWString());
    Launcher* launcher = &L;
    runAsync(
        this,
        [launcher, file, name, api, post, res, cancel, onProgress]() {
            *res = importPack(*launcher, file, ss(name), api, post, cancel.get(), onProgress);
        },
        [this, res, name, progressDlg](const QString& err) {
            if (progressDlg) {
                progressDlg->hide();
                progressDlg->deleteLater();
            }
            installing_ = false;
            setBusy(false);
            modeStack_->setEnabled(true);
            if (err == QString::fromUtf8(kCancelled)) {
                statusLabel_->setText(T("Импорт отменён, сборка не создана"));
                return;
            }
            if (!err.isEmpty()) {
                statusLabel_->setText(T("Ошибка"));
                QMessageBox::critical(this, T("Импорт сборки"), err);
                return;
            }
            if (!res->skipped.empty()) {
                QStringList lines;
                for (auto& s : res->skipped) lines << qs(s);
                QMessageBox::warning(this, T("Импорт сборки"),
                                     T("Сборка создана, но некоторые файлы не скачались — поставьте их вручную:\n\n") +
                                         lines.mid(0, 15).join("\n"));
            }
            created_ = name;
            accept();
        });
}

void CreateInstanceDialog::setMode(int id) {
    if (auto* b = tabGroup_->button(id)) b->setChecked(true);
    modeStack_->setCurrentIndex(id);
    okBtn_->setText(id == 1 ? T("Импортировать") : T("Создать"));
    setWindowTitle(id == 1 ? T("Импорт сборки") : T("Новая сборка"));
}

void CreateInstanceDialog::startImport(const QString& file) {
    setMode(1);
    importPath_->setText(QDir::toNativeSeparators(file));
    importNameEdited_ = false;
    readImportFile();
}
