#include "ModsDialog.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QDesktopServices>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>
#include <memory>

#include "Async.h"
#include "Common.h"
#include "ImageUtil.h"
#include "ModVersionDialog.h"
#include "SettingsDialog.h"

namespace {
QColor sourceColor(ModSource s) { return s == ModSource::CurseForge ? QColor("#f16436") : QColor("#1bd96a"); }

QPixmap downloadsIcon(int size, qreal dpr) {
    const int px = qRound(size * dpr);
    QPixmap pix = QPixmap(":/downloads.png").scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPainter p(&pix);
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(pix.rect(), QColor("#8a93a8"));
    p.end();
    pix.setDevicePixelRatio(dpr);
    return pix;
}

QString cleanHtml(QString html) {
    html.remove(QRegularExpression(R"(<iframe[^>]*>.*?</iframe>)",
                                   QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption));
    html.remove(QRegularExpression(R"(\s(style|color|bgcolor|class)\s*=\s*("[^"]*"|'[^']*'))",
                                   QRegularExpression::CaseInsensitiveOption));
    html.replace(QRegularExpression(R"((src\s*=\s*["'])//)", QRegularExpression::CaseInsensitiveOption), "\1https://");
    return html;
}

QString cleanMarkdown(QString md) { return cleanHtml(md); }

QString linkHtml(const QString& text, const QString& url) {
    return QStringLiteral("<a style=\"color:#8b9bff; text-decoration:none;\" href=\"%1\">%2</a>")
        .arg(url.toHtmlEscaped(), text.toHtmlEscaped());
}

QString typeTitle(ContentType t) {
    switch (t) {
        case ContentType::Mod: return T("Моды");
        case ContentType::ResourcePack: return T("Ресурспаки");
        case ContentType::Shader: return T("Шейдеры");
        case ContentType::DataPack: return T("Наборы данных");
    }
    return {};
}
}

ModsDialog::ModsDialog(Launcher& launcher, const Instance& instance, ContentType type, QWidget* parent)
    : QDialog(parent), L(launcher), inst_(instance), type_(type) {
    setWindowTitle(typeTitle(type_) + " — " + qs(inst_.name));
    resize(1100, 720);
    setMinimumSize(860, 560);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(26, 22, 26, 18);
    root->setSpacing(12);

    root->addWidget(makeLabel(T("Скачать: ") + typeTitle(type_).toLower(), "title"));
    root->addWidget(makeLabel(T("Сборка: ") + qs(inst_.name) + QStringLiteral("  •  Minecraft ") + qs(inst_.mcVersion) +
                                  QStringLiteral("  •  ") + loaderName(inst_.loader),
                              "muted"));

    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    mrBtn_ = new QPushButton(QIcon(":/modrinth.png"), "Modrinth");
    cfBtn_ = new QPushButton(QIcon(":/curseforge.png"), "CurseForge");
    auto* group = new QButtonGroup(this);
    for (auto* b : {mrBtn_, cfBtn_}) {
        b->setCheckable(true);
        b->setProperty("variant", "tab");
        b->setMinimumWidth(130);
        b->setIconSize(QSize(18, 18));
        group->addButton(b);
        row->addWidget(b);
    }
    mrBtn_->setChecked(true);
    row->addSpacing(6);
    query_ = new QLineEdit;
    query_->setPlaceholderText(type_ == ContentType::Mod ? T("Название мода (например: sodium, journeymap)")
                             : type_ == ContentType::Shader ? T("Название шейдера (например: complementary, bsl)")
                             : type_ == ContentType::DataPack ? T("Название набора данных (например: veinminer, terralith)")
                                                             : T("Название ресурспака (например: faithful)"));
    query_->setClearButtonEnabled(true);
    searchBtn_ = new QPushButton(T("Найти"));
    searchBtn_->setProperty("variant", "primary");
    searchBtn_->setMinimumWidth(110);
    row->addWidget(query_, 1);
    row->addWidget(searchBtn_);
    root->addLayout(row);

    auto* split = new QSplitter(Qt::Horizontal);
    split->setHandleWidth(12);
    split->setChildrenCollapsible(false);

    list_ = new QListWidget;
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setMinimumWidth(380);
    list_->viewport()->installEventFilter(this);
    list_->installEventFilter(this);
    split->addWidget(list_);

    detailsStack_ = new QStackedWidget;
    detailsStack_->setObjectName("panel");
    detailsStack_->setMinimumWidth(340);

    auto* phPage = new QWidget;
    auto* phLay = new QVBoxLayout(phPage);
    phLay->addStretch();
    placeholder_ = makeLabel(T("Выберите мод в списке, чтобы увидеть подробности.\n"
                             "Галочкой отмечайте моды для установки — можно сразу несколько."),
                             "muted");
    placeholder_->setAlignment(Qt::AlignCenter);
    placeholder_->setWordWrap(true);
    phLay->addWidget(placeholder_);
    keyBtn_ = new QPushButton(T("Указать API-ключ CurseForge"));
    keyBtn_->setProperty("variant", "primary");
    keyBtn_->hide();
    phLay->addWidget(keyBtn_, 0, Qt::AlignCenter);
    phLay->addStretch();
    detailsStack_->addWidget(phPage);

    auto* dPage = new QWidget;
    auto* d = new QVBoxLayout(dPage);
    d->setContentsMargins(18, 16, 18, 12);
    d->setSpacing(8);
    auto* head = new QHBoxLayout;
    head->setSpacing(14);
    dIcon_ = new QLabel;
    dIcon_->setFixedSize(72, 72);
    head->addWidget(dIcon_, 0, Qt::AlignTop);
    auto* headText = new QVBoxLayout;
    headText->setSpacing(2);
    dTitle_ = makeLabel("", "h2");
    dTitle_->setWordWrap(true);
    dAuthor_ = makeLabel("", "muted");
    dStats_ = makeLabel("", "small");
    dStats_->setWordWrap(true);
    headText->addWidget(dTitle_);
    headText->addWidget(dAuthor_);
    auto* statsRow = new QHBoxLayout;
    statsRow->setSpacing(5);
    auto* dDlIcon = new QLabel;
    dDlIcon->setPixmap(downloadsIcon(14, devicePixelRatioF()));
    dDlIcon->setToolTip(T("Загрузки"));
    dDownloads_ = makeLabel("", "small");
    statsRow->addWidget(dDlIcon, 0, Qt::AlignTop);
    statsRow->addWidget(dDownloads_, 0, Qt::AlignTop);
    statsRow->addWidget(dStats_, 1, Qt::AlignTop);
    headText->addLayout(statsRow);
    headText->addStretch();
    head->addLayout(headText, 1);
    d->addLayout(head);

    dCats_ = makeLabel("", "small");
    dCats_->setWordWrap(true);
    d->addWidget(dCats_);

    auto* actions = new QHBoxLayout;
    dVerBox_ = new QComboBox;
    dVerBox_->setMinimumWidth(240);
    dVerBox_->setMaxVisibleItems(20);
    dVerBox_->setToolTip(T("Версия, которая будет установлена"));
    actions->addWidget(dVerBox_, 1);
    dSelectBtn_ = new QPushButton;
    dSelectBtn_->setProperty("variant", "primary");
    dSelectBtn_->setMinimumWidth(190);
    actions->addWidget(dSelectBtn_);
    d->addLayout(actions);

    dVersion_ = makeLabel("", "small");
    dVersion_->setWordWrap(true);
    dVersion_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    d->addWidget(dVersion_);
    dLinks_ = makeLabel("", "small");
    dLinks_->setWordWrap(true);
    dLinks_->setTextFormat(Qt::RichText);
    dLinks_->setOpenExternalLinks(true);
    d->addWidget(dLinks_);
    d->addWidget(makeSeparator());

    dBody_ = new RemoteTextBrowser(L.root / "cache" / "images");
    dBody_->setOpenExternalLinks(true);
    dBody_->setFrameShape(QFrame::NoFrame);
    QPalette pal = dBody_->palette();
    pal.setColor(QPalette::Link, QColor("#8b9bff"));
    pal.setColor(QPalette::LinkVisited, QColor("#a78bfa"));
    dBody_->setPalette(pal);
    dBody_->document()->setDefaultStyleSheet("a { color: #8b9bff; } h1, h2, h3 { color: #ffffff; }");
    d->addWidget(dBody_, 1);
    detailsStack_->addWidget(dPage);

    split->addWidget(detailsStack_);
    split->setStretchFactor(0, 5);
    split->setStretchFactor(1, 4);
    root->addWidget(split, 1);

    status_ = makeLabel("", "small");
    status_->setWordWrap(true);
    installedLbl_ = makeLabel("", "small");
    selCount_ = makeLabel("", "muted");
    progress_ = new QProgressBar;
    progress_->setRange(0, 0);
    progress_->setTextVisible(false);
    progress_->setFixedWidth(140);
    progress_->hide();

    auto* bottom = new QHBoxLayout;
    auto* folder = new QPushButton(T("Папка модов"));
    clearBtn_ = new QPushButton(T("Сбросить выбор"));
    installBtn_ = new QPushButton;
    installBtn_->setProperty("variant", "primary");
    installBtn_->setMinimumWidth(230);
    auto* close = new QPushButton(T("Закрыть"));
    bottom->addWidget(folder);
    bottom->addWidget(status_, 1);
    bottom->addWidget(progress_);
    bottom->addWidget(selCount_);
    bottom->addWidget(clearBtn_);
    bottom->addWidget(close);
    bottom->addWidget(installBtn_);
    root->addLayout(bottom);
    root->addWidget(installedLbl_);

    connect(mrBtn_, &QPushButton::clicked, this, [this] { setSource(ModSource::Modrinth); });
    connect(cfBtn_, &QPushButton::clicked, this, [this] { setSource(ModSource::CurseForge); });
    connect(searchBtn_, &QPushButton::clicked, this, [this] { search(); });
    connect(query_, &QLineEdit::returnPressed, this, [this] { search(); });
    connect(installBtn_, &QPushButton::clicked, this, [this] { installSelected(); });
    connect(dVerBox_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (current_ < 0 || current_ >= static_cast<int>(results_.size()) || i < 0) return;
        const QString id = dVerBox_->itemData(i).toString();
        if (!id.isEmpty()) chosenVersion_[results_[static_cast<size_t>(current_)].key()] = ss(id);
    });
    connect(clearBtn_, &QPushButton::clicked, this, [this] {
        selected_.clear();
        rebuildList();
        updateSelectionUi();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(folder, &QPushButton::clicked, this, [this] {
        fs::create_directories(contentDir(inst_, type_));
        QDesktopServices::openUrl(QUrl::fromLocalFile(qpath(contentDir(inst_, type_))));
    });
    connect(keyBtn_, &QPushButton::clicked, this, [this] {
        SettingsDialog dlg(L, this);
        if (dlg.exec() == QDialog::Accepted) search();
    });
    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        auto* it = list_->item(row);
        showDetails(it ? it->data(Qt::UserRole).toInt() : -1);
    });
    connect(list_, &QListWidget::itemChanged, this, [this](QListWidgetItem* it) {
        if (fillingList_) return;
        const int i = it->data(Qt::UserRole).toInt();
        if (i < 0 || i >= static_cast<int>(results_.size())) return;
        setSelected(results_[static_cast<size_t>(i)], it->checkState() == Qt::Checked);
    });
    connect(dSelectBtn_, &QPushButton::clicked, this, [this] {
        if (current_ < 0 || current_ >= static_cast<int>(results_.size())) return;
        const auto& p = results_[static_cast<size_t>(current_)];
        setSelected(p, !selected_.count(p.key()));
    });

    updateInstalled();
    updateSelectionUi();
    if (type_ == ContentType::Mod && inst_.loader == "vanilla") {
        status_->setText(T("Для модов нужна сборка с загрузчиком модов (Fabric, Quilt, Forge или NeoForge)."));
        for (auto* w : std::initializer_list<QWidget*>{mrBtn_, cfBtn_, query_, searchBtn_}) w->setEnabled(false);
        return;
    }
    search();
}

void ModsDialog::setSource(ModSource src) {
    if (src == source_) return;
    source_ = src;
    search();
}

void ModsDialog::refreshBusy() {
    searchBtn_->setEnabled(!searching_ && !(type_ == ContentType::Mod && inst_.loader == "vanilla"));
    progress_->setVisible(searching_ || installing_);
    updateSelectionUi();
}

void ModsDialog::search() {
    const QString q = query_->text().trimmed();
    const int token = ++token_;
    const ModSource src = source_;
    results_.clear();
    rebuildList();
    showDetails(-1);

    if (src == ModSource::CurseForge && L.curseforgeKey().empty()) {
        placeholder_->setText(T("Для CurseForge нужен API-ключ.\n\n"
                              "Его можно бесплатно получить на console.curseforge.com (раздел API Keys) "
                              "и указать в настройках лаунчера."));
        keyBtn_->show();
        status_->setText(T("CurseForge: не указан API-ключ"));
        searching_ = false;
        refreshBusy();
        return;
    }

    searching_ = true;
    refreshBusy();
    status_->setText(T("Ищу на ") + modSourceName(src) + "...");
    auto res = std::make_shared<std::vector<ModProject>>();
    const ModApi a = api();
    runAsync(
        this, [this, q, res, src, a]() { *res = searchMods(src, type_, inst_, ss(q), a); },
        [this, token, res](const QString& err) {
            if (token != token_) return;
            searching_ = false;
            refreshBusy();
            if (!err.isEmpty()) {
                status_->setText(err);
                placeholder_->setText(err);
                return;
            }
            results_ = std::move(*res);
            rebuildList();
            status_->setText(results_.empty() ? T("Ничего не найдено")
                                              : QString(T("Найдено: %1")).arg(results_.size()));
            if (list_->count() > 0) list_->setCurrentRow(0);
            loadIcons(token);
        });
}

void ModsDialog::rebuildList() {
    const int keepRow = list_->currentRow();
    fillingList_ = true;
    list_->blockSignals(true);
    list_->clear();
    rowIcons_.assign(results_.size(), nullptr);
    for (size_t i = 0; i < results_.size(); i++) {
        const ModProject& p = results_[i];
        auto* item = new QListWidgetItem(list_);
        item->setSizeHint(QSize(0, 64));
        item->setData(Qt::UserRole, static_cast<int>(i));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(selected_.count(p.key()) ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(qs(p.description));

        auto* w = new QWidget;
        w->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(36, 8, 12, 8);
        h->setSpacing(12);
        auto* icon = new QLabel;
        icon->setFixedSize(40, 40);
        icon->setPixmap(iconPixmap(p, 40));
        rowIcons_[i] = icon;
        h->addWidget(icon);

        auto* v = new QVBoxLayout;
        v->setSpacing(1);
        auto* titleRow = new QHBoxLayout;
        titleRow->setSpacing(6);
        auto* title = new ElidedLabel(qs(p.title));
        QFont f = title->font();
        f.setBold(true);
        title->setFont(f);
        titleRow->addWidget(title, 1);
        if (installedKeys_.count(p.key())) {
            auto* chip = makeLabel(T("✓ установлен"), "small");
            setThemedStyle(chip, "color: #22c55e;");
            titleRow->addWidget(chip);
        }
        auto* desc = new ElidedLabel(qs(p.description));
        desc->setProperty("role", "muted");
        v->addLayout(titleRow);
        v->addWidget(desc);
        h->addLayout(v, 1);
        auto* dl = new QHBoxLayout;
        dl->setSpacing(5);
        dl->addWidget(makeLabel(shortNumber(p.downloads), "small"));
        auto* dlIcon = new QLabel;
        dlIcon->setPixmap(downloadsIcon(14, devicePixelRatioF()));
        dlIcon->setToolTip(T("Загрузки"));
        dl->addWidget(dlIcon);
        h->addLayout(dl);
        list_->setItemWidget(item, w);
    }
    list_->blockSignals(false);
    fillingList_ = false;
    if (keepRow >= 0 && keepRow < list_->count()) list_->setCurrentRow(keepRow);
}

void ModsDialog::setSelected(const ModProject& p, bool on) {
    if (on) selected_[p.key()] = p;
    else selected_.erase(p.key());
    fillingList_ = true;
    for (int r = 0; r < list_->count(); r++) {
        auto* it = list_->item(r);
        const int i = it->data(Qt::UserRole).toInt();
        if (i >= 0 && i < static_cast<int>(results_.size()) && results_[static_cast<size_t>(i)].key() == p.key())
            it->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    }
    fillingList_ = false;
    updateSelectionUi();
    renderDetails();
}

void ModsDialog::updateSelectionUi() {
    const int n = static_cast<int>(selected_.size());
    installBtn_->setText(installing_ ? T("Устанавливаю...")
                                     : QString(T("Установить выбранные (%1)")).arg(n));
    installBtn_->setEnabled(n > 0 && !installing_);
    clearBtn_->setEnabled(n > 0 && !installing_);
    clearBtn_->setVisible(n > 0);
    selCount_->setVisible(n > 0);
    selCount_->setText(QString(T("Выбрано: %1")).arg(n));
    QStringList names;
    for (auto& [k, p] : selected_) names << QString("%1  (%2)").arg(qs(p.title), modSourceName(p.source));
    selCount_->setToolTip(names.join('\n'));
}

void ModsDialog::updateInstalled() {
    installedKeys_ = installedModKeys(inst_, type_);
    const auto items = scanInstalled(inst_, type_);
    installedLbl_->setText(QString(T("Уже установлено: %1")).arg(items.size()));
}

void ModsDialog::showDetails(int index) {
    current_ = index;
    if (index < 0 || index >= static_cast<int>(results_.size())) {
        keyBtn_->hide();
        placeholder_->setText(T("Выберите мод в списке, чтобы увидеть подробности.\n"
                              "Галочкой отмечайте моды для установки — можно сразу несколько."));
        detailsStack_->setCurrentIndex(0);
        return;
    }
    detailsStack_->setCurrentIndex(1);
    renderDetails();

    const ModProject p = results_[static_cast<size_t>(index)];
    const std::string key = p.key();
    if (!versions_.count(key) && !versionErrors_.count(key)) loadVersions(results_[static_cast<size_t>(index)]);
    if (details_.count(key) || detailsErrors_.count(key)) return;

    auto res = std::make_shared<ModDetails>();
    const ModApi a = api();
    runAsync(
        this, [this, p, res, a]() { *res = fetchModDetails(p, inst_, a); },
        [this, key, res](const QString& err) {
            if (err.isEmpty()) details_[key] = std::move(*res);
            else detailsErrors_[key] = ss(err);
            if (current_ >= 0 && current_ < static_cast<int>(results_.size()) &&
                results_[static_cast<size_t>(current_)].key() == key)
                renderDetails();
        });
}

void ModsDialog::renderDetails() {
    if (current_ < 0 || current_ >= static_cast<int>(results_.size())) return;
    const ModProject& p = results_[static_cast<size_t>(current_)];
    const std::string key = p.key();

    dIcon_->setPixmap(iconPixmap(p, 72));
    dTitle_->setText(qs(p.title));
    dAuthor_->setText((p.author.empty() ? QString() : T("от ") + qs(p.author) + "  •  ") +
                      QString("<span style=\"color:%1\">%2</span>")
                          .arg(sourceColor(p.source).name(), modSourceName(p.source)));
    QStringList stats;
    dDownloads_->setText(shortNumber(p.downloads));
    if (p.follows > 0)
        stats << shortNumber(p.follows) + (p.source == ModSource::CurseForge ? T(" лайков") : T(" подписчиков"));
    if (!p.updated.empty()) stats << T("обновлён ") + qs(p.updated);
    dStats_->setText(stats.isEmpty() ? QString() : QStringLiteral("•  ") + stats.join("  •  "));
    QStringList cats;
    for (auto& c : p.categories) cats << qs(c);
    dCats_->setText(cats.isEmpty() ? QString() : T("Категории: ") + cats.join(", "));
    dCats_->setVisible(!cats.isEmpty());

    const bool installed = installedKeys_.count(key) > 0;
    const bool chosen = selected_.count(key) > 0;
    if (installed && !chosen) {
        dSelectBtn_->setText(T("✓ Уже установлен"));
        dSelectBtn_->setEnabled(false);
    } else {
        dSelectBtn_->setText(chosen ? T("Убрать из установки") : T("Добавить в установку"));
        dSelectBtn_->setEnabled(!installing_ || chosen);
        dSelectBtn_->setProperty("variant", chosen ? "" : "primary");
        dSelectBtn_->style()->unpolish(dSelectBtn_);
        dSelectBtn_->style()->polish(dSelectBtn_);
    }

    QStringList links;
    links << linkHtml(QString(T("Открыть на %1")).arg(modSourceName(p.source)), qs(p.pageUrl));

    auto dit = details_.find(key);
    auto eit = detailsErrors_.find(key);
    if (dit != details_.end()) {
        const ModDetails& d = dit->second;
        QStringList info;
        const auto vit = versions_.find(key);
        const bool haveList = vit != versions_.end() && !vit->second.empty();
        if (d.versionName.empty() && !haveList)
            info << QString(T("<span style=\"color:#ff6b70\">Нет версии под Minecraft %1 (%2)</span>"))
                        .arg(qs(inst_.mcVersion), loaderName(inst_.loader));
        else if (!haveList)
            info << T("Будет установлено: <b>") + qs(d.versionName).toHtmlEscaped() + "</b>" +
                        (d.fileName.empty() ? QString() : T("<br>Файл: ") + qs(d.fileName).toHtmlEscaped());
        if (!d.requiredDeps.empty()) {
            QStringList deps;
            for (auto& s : d.requiredDeps) deps << qs(s).toHtmlEscaped();
            info << T("Зависимости (скачаются автоматически): ") + deps.join(", ");
        }
        if (!d.license.empty()) info << T("Лицензия: ") + qs(d.license).toHtmlEscaped();
        dVersion_->setTextFormat(Qt::RichText);
        dVersion_->setText(info.join("<br>"));
        for (auto& [label, url] : d.links) links << linkHtml(qs(label), qs(url));

        const QString body = qs(d.body);
        if (body.trimmed().isEmpty()) dBody_->setPlainText(qs(p.description));
        else if (d.bodyIsHtml) dBody_->setHtml(cleanHtml(body));
        else dBody_->setMarkdown(cleanMarkdown(body));
    } else if (eit != detailsErrors_.end()) {
        dVersion_->setTextFormat(Qt::PlainText);
        dVersion_->setText(T("Не удалось загрузить подробности: ") + qs(eit->second));
        dBody_->setPlainText(qs(p.description));
    } else {
        dVersion_->setTextFormat(Qt::PlainText);
        dVersion_->setText(T("Загружаю подробности..."));
        dBody_->setPlainText(qs(p.description));
    }
    fillVersionBox();
    dLinks_->setText(links.join("  •  "));
}

QPixmap ModsDialog::iconPixmap(const ModProject& p, int size) const {
    auto it = imageCache().constFind(qs(p.iconUrl));
    if (it != imageCache().constEnd() && !it->isNull()) return roundedPixmap(*it, size, devicePixelRatioF());
    return avatarPixmap(qs(p.title), QColor("#3b4478"), size);
}

void ModsDialog::loadIcons(int token) {
    const fs::path cacheDir = L.root / "cache" / "icons";
    QPointer<ModsDialog> self(this);
    for (auto& p : results_)
        requestImage(this, cacheDir, qs(p.iconUrl), 144, [self, token](const QString& url) {
            if (self) self->onIconLoaded(url, token);
        });
}

void ModsDialog::onIconLoaded(const QString& url, int token) {
    if (token != token_ || imageCache().value(url).isNull()) return;
    for (size_t i = 0; i < results_.size() && i < rowIcons_.size(); i++)
        if (rowIcons_[i] && qs(results_[i].iconUrl) == url) rowIcons_[i]->setPixmap(iconPixmap(results_[i], 40));
    if (current_ >= 0 && current_ < static_cast<int>(results_.size()) &&
        qs(results_[static_cast<size_t>(current_)].iconUrl) == url)
        dIcon_->setPixmap(iconPixmap(results_[static_cast<size_t>(current_)], 72));
}

void ModsDialog::installSelected() {
    if (selected_.empty() || installing_) return;
    std::vector<ModProject> todo;
    std::vector<std::string> vers;
    for (auto& [k, p] : selected_) {
        todo.push_back(p);
        auto c = chosenVersion_.find(k);
        vers.push_back(c != chosenVersion_.end() ? c->second : std::string());
    }

    installing_ = true;
    refreshBusy();
    renderDetails();
    status_->setText(T("Начинаю установку..."));

    struct Outcome {
        std::vector<std::string> okKeys;
        QStringList errors;
    };
    auto out = std::make_shared<Outcome>();
    const ModApi a = api();
    QPointer<ModsDialog> self(this);
    auto post = [self](const QString& text) {
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, text]() {
                if (self) self->status_->setText(text);
            },
            Qt::QueuedConnection);
    };

    runAsync(
        this,
        [this, todo, vers, out, a, post]() {
            std::set<std::string> visited;
            for (size_t i = 0; i < todo.size(); i++) {
                const ModProject& p = todo[i];
                const QString prefix = QString("[%1/%2] ").arg(i + 1).arg(todo.size());
                post(prefix + qs(p.title) + "...");
                try {
                    installMod(p.source, p.type, inst_, p.id, a, visited,
                               [&](const std::string& msg) { post(prefix + qs(msg)); }, vers[i]);
                    out->okKeys.push_back(p.key());
                } catch (const std::exception& e) {
                    out->errors << qs(p.title) + ": " + QString::fromUtf8(e.what());
                }
            }
        },
        [this, out, total = todo.size()](const QString& err) {
            installing_ = false;
            for (auto& k : out->okKeys) selected_.erase(k);
            if (!out->okKeys.empty()) changed_ = true;
            updateInstalled();
            rebuildList();
            refreshBusy();
            renderDetails();
            if (!err.isEmpty()) out->errors << err;
            const QString summary =
                QString(T("Установлено %1 из %2 (вместе с зависимостями)")).arg(out->okKeys.size()).arg(total);
            status_->setText(summary);
            if (!out->errors.isEmpty())
                QMessageBox::warning(this, T("Установка модов"),
                                     summary + T("\n\nНе удалось установить:\n\n") + out->errors.join("\n\n"));
        });
}

static void toggleCheck(QListWidgetItem* it) {
    if (it && (it->flags() & Qt::ItemIsUserCheckable))
        it->setCheckState(it->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
}

bool ModsDialog::eventFilter(QObject* obj, QEvent* ev) {
    if (obj == list_->viewport()) {
        const auto t = ev->type();
        if (t == QEvent::MouseButtonPress || t == QEvent::MouseButtonDblClick || t == QEvent::MouseButtonRelease) {
            auto* me = static_cast<QMouseEvent*>(ev);
            const QPoint pos = me->position().toPoint();
            QListWidgetItem* it = list_->itemAt(pos);
            if (it && me->button() == Qt::LeftButton && pos.x() - list_->visualItemRect(it).left() < 34) {
                if (t != QEvent::MouseButtonRelease) {
                    list_->setCurrentItem(it);
                    toggleCheck(it);
                }
                return true;
            }
        }
    } else if (obj == list_ && ev->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(ev);
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter || ke->key() == Qt::Key_Space) {
            toggleCheck(list_->currentItem());
            return true;
        }
    }
    return QDialog::eventFilter(obj, ev);
}

void ModsDialog::loadVersions(const ModProject& p) {
    const std::string key = p.key();
    auto res = std::make_shared<std::vector<ModVersion>>();
    const ModApi a = api();
    const Instance inst = inst_;
    runAsync(
        this, [p, res, a, inst]() { *res = listModVersions(p.source, p.type, inst, p.id, a); },
        [this, key, res](const QString& err) {
            if (err.isEmpty()) versions_[key] = std::move(*res);
            else versionErrors_[key] = ss(err);
            if (current_ >= 0 && current_ < static_cast<int>(results_.size()) &&
                results_[static_cast<size_t>(current_)].key() == key)
                renderDetails();
        });
}

void ModsDialog::fillVersionBox() {
    dVerBox_->blockSignals(true);
    dVerBox_->clear();
    if (current_ < 0 || current_ >= static_cast<int>(results_.size())) {
        dVerBox_->blockSignals(false);
        return;
    }
    const std::string key = results_[static_cast<size_t>(current_)].key();
    const auto vit = versions_.find(key);
    const auto eit = versionErrors_.find(key);
    if (vit == versions_.end()) {
        dVerBox_->addItem(eit != versionErrors_.end() ? T("Не удалось загрузить версии") : T("Загружаю версии..."));
        if (eit != versionErrors_.end()) dVerBox_->setToolTip(qs(eit->second));
        dVerBox_->setEnabled(false);
    } else if (vit->second.empty()) {
        dVerBox_->addItem(T("Нет подходящих версий"));
        dVerBox_->setEnabled(false);
    } else {
        const auto& list = vit->second;
        const int def = defaultVersionIndex(list);
        int select = def;
        const auto cit = chosenVersion_.find(key);
        for (size_t i = 0; i < list.size(); i++) {
            QString text = versionText(list[i]);
            if (static_cast<int>(i) == def) text += T("  (последняя)");
            dVerBox_->addItem(text, qs(list[i].id));
            dVerBox_->setItemData(static_cast<int>(i), qs(list[i].fileName), Qt::ToolTipRole);
            if (cit != chosenVersion_.end() && list[i].id == cit->second) select = static_cast<int>(i);
        }
        dVerBox_->setCurrentIndex(qMax(0, select));
        const bool installed = installedKeys_.count(key) > 0 && !selected_.count(key);
        dVerBox_->setEnabled(!installing_ && !installed);
    }
    dVerBox_->blockSignals(false);
}
