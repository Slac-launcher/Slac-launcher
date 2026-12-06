#include "ConfigPage.h"

#include <QDesktopServices>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QUrl>
#include <QVBoxLayout>
#include <climits>
#include <map>
#include <memory>

#include "Common.h"
#include "GameLog.h"
#include "ToggleSwitch.h"
#include "modconfig.hpp"

namespace {

class FileCard : public QFrame {
public:
    FileCard(const fs::path& full, const QString& rel, const Instance* inst, QWidget* parent = nullptr)
        : QFrame(parent), full_(full), rel_(rel), inst_(inst) {
        setObjectName("panel");
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(0);

        header_ = new QPushButton;
        header_->setCursor(Qt::PointingHandCursor);
        header_->setMinimumHeight(46);
        setThemedStyle(header_, "QPushButton { background: transparent; border: none; border-radius: 10px; text-align: left; }"
                               "QPushButton:hover { background: #20253a; }");
        auto* h = new QHBoxLayout(header_);
        h->setContentsMargins(14, 6, 14, 6);
        const int slash = rel.lastIndexOf('/');
        auto* name = new QLabel(slash >= 0 ? rel.mid(slash + 1) : rel);
        QFont bf = name->font();
        bf.setBold(true);
        name->setFont(bf);
        auto* folder = makeLabel(slash >= 0 ? rel.left(slash + 1) : QString(), "small");
        arrow_ = new QLabel(QStringLiteral("▼"));
        setThemedStyle(arrow_, "color: #8b9bff;");
        for (QWidget* w : {static_cast<QWidget*>(name), static_cast<QWidget*>(folder), static_cast<QWidget*>(arrow_)})
            w->setAttribute(Qt::WA_TransparentForMouseEvents);
        h->addWidget(name);
        h->addSpacing(8);
        h->addWidget(folder, 1);
        h->addWidget(arrow_);
        v->addWidget(header_);

        body_ = new QWidget;
        body_->hide();
        bodyLayout_ = new QVBoxLayout(body_);
        bodyLayout_->setContentsMargins(16, 4, 16, 14);
        bodyLayout_->setSpacing(6);
        v->addWidget(body_);

        connect(header_, &QPushButton::clicked, this, [this] { setExpanded(!body_->isVisible()); });
    }

    const QString& relPath() const { return rel_; }

private:
    void setExpanded(bool on) {
        if (on && !built_) build();
        body_->setVisible(on);
        arrow_->setText(on ? QStringLiteral("▲") : QStringLiteral("▼"));
    }

    void build() {
        built_ = true;
        while (QLayoutItem* it = bodyLayout_->takeAt(0)) {
            if (it->widget()) it->widget()->deleteLater();
            delete it;
        }
        dirty_.clear();
        try {
            file_ = std::make_unique<ConfigFile>(parseConfigFile(full_));
        } catch (const std::exception& e) {
            bodyLayout_->addWidget(makeLabel(T("Не удалось прочитать файл: ") + qs(e.what()), "small"));
            addFooter(false);
            return;
        }
        if (file_->entries.empty()) {
            auto* l = makeLabel(T("В этом файле нет простых настроек для редактирования — откройте его в редакторе."), "small");
            l->setWordWrap(true);
            bodyLayout_->addWidget(l);
            addFooter(false);
            return;
        }

        if (!file_->header.empty()) bodyLayout_->addWidget(commentLabel(file_->header, true));

        std::string lastSection = "\x01";
        for (size_t i = 0; i < file_->entries.size(); i++) {
            const ConfigEntry& e = file_->entries[i];
            if (e.section != lastSection) {
                lastSection = e.section;
                if (!e.section.empty()) {
                    auto* s = makeLabel(qs(e.section).toUpper(), "small");
                    setThemedStyle(s, "color: #7d879c; font-weight: 600; padding-top: 8px;");
                    bodyLayout_->addWidget(s);
                }
                auto sc = file_->sectionComments.find(e.section);
                if (sc != file_->sectionComments.end()) bodyLayout_->addWidget(commentLabel(sc->second, false));
            }
            bodyLayout_->addWidget(makeRow(i));
        }
        addFooter(true);
    }

    static QLabel* commentLabel(const std::string& text, bool fileHeader) {
        QString c = qs(text);
        const QString full = c;
        if (c.size() > 700) c = c.left(697) + "...";
        auto* l = makeLabel(c, "small");
        l->setWordWrap(true);
        l->setTextFormat(Qt::PlainText);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        if (full.size() > 700) l->setToolTip(full);
        setThemedStyle(l, fileHeader ? "color: #aab4cb; background: #1f2433; border-radius: 8px; padding: 8px 10px;"
                                    : "color: #8a93a8;");
        return l;
    }

    QWidget* makeRow(size_t idx) {
        const ConfigEntry& e = file_->entries[idx];
        auto* row = new QWidget;
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 2, 0, 2);
        h->setSpacing(12);
        auto* texts = new QVBoxLayout;
        texts->setSpacing(0);
        auto* key = new QLabel(qs(e.key));
        key->setTextInteractionFlags(Qt::TextSelectableByMouse);
        texts->addWidget(key);
        if (!e.comment.empty()) texts->addWidget(commentLabel(e.comment, false));
        h->addLayout(texts, 1);

        const QString value = qs(e.value);
        auto mark = [this, idx](const std::string& v) {
            if (v == file_->entries[idx].value) dirty_.erase(idx);
            else dirty_[idx] = v;
            updateFooter();
        };
        const bool suffixed = !value.isEmpty() && value.back().isLetter();
        if (e.type == ConfigEntry::Type::Bool) {
            auto* sw = new ToggleSwitch;
            sw->setCheckedNow(value.compare("true", Qt::CaseInsensitive) == 0);
            connect(sw, &ToggleSwitch::toggled, this, [mark](bool on) { mark(on ? "true" : "false"); });
            auto* state = makeLabel(sw->isChecked() ? T("Вкл") : T("Выкл"), "small");
            state->setMinimumWidth(40);
            connect(sw, &ToggleSwitch::toggled, state, [state](bool on) { state->setText(on ? T("Вкл") : T("Выкл")); });
            h->addWidget(state);
            h->addWidget(sw);
        } else if (e.type == ConfigEntry::Type::Int && !suffixed && value.toLongLong() >= INT_MIN && value.toLongLong() <= INT_MAX) {
            auto* sb = new QSpinBox;
            sb->setRange(INT_MIN, INT_MAX);
            sb->setValue(value.toInt());
            sb->setMinimumWidth(140);
            connect(sb, &QSpinBox::valueChanged, this, [mark](int v) { mark(std::to_string(v)); });
            h->addWidget(sb);
        } else if (e.type == ConfigEntry::Type::Float && !suffixed) {
            const int dot = value.indexOf('.');
            const int decimals = (dot < 0 || value.contains('e', Qt::CaseInsensitive)) ? 2 : qBound(1, int(value.size() - dot - 1), 6);
            auto* sb = new QDoubleSpinBox;
            sb->setDecimals(decimals);
            sb->setRange(-1e12, 1e12);
            sb->setSingleStep(decimals >= 2 ? 0.05 : 0.5);
            sb->setValue(value.toDouble());
            sb->setMinimumWidth(140);
            connect(sb, &QDoubleSpinBox::valueChanged, this,
                    [mark, decimals](double v) { mark(ss(QString::number(v, 'f', decimals))); });
            h->addWidget(sb);
        } else {
            auto* le = new QLineEdit(value);
            le->setMinimumWidth(220);
            connect(le, &QLineEdit::textEdited, this, [mark](const QString& t) { mark(ss(t)); });
            h->addWidget(le);
        }
        return row;
    }

    void addFooter(bool editable) {
        auto* f = new QHBoxLayout;
        f->setContentsMargins(0, 8, 0, 0);
        status_ = makeLabel("", "small");
        status_->setWordWrap(true);
        f->addWidget(status_, 1);
        auto* open = new QPushButton(T("Открыть в редакторе"));
        f->addWidget(open);
        connect(open, &QPushButton::clicked, this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(qpath(full_))); });
        if (editable) {
            revert_ = new QPushButton(T("Отменить изменения"));
            save_ = new QPushButton(T("Сохранить"));
            save_->setProperty("variant", "primary");
            save_->setMinimumWidth(120);
            f->addWidget(revert_);
            f->addWidget(save_);
            connect(revert_, &QPushButton::clicked, this, [this] { build(); });
            connect(save_, &QPushButton::clicked, this, [this] { save(); });
        } else {
            save_ = revert_ = nullptr;
        }
        auto* w = new QWidget;
        w->setLayout(f);
        bodyLayout_->addWidget(w);
        updateFooter();
    }

    void updateFooter() {
        if (!save_) return;
        save_->setEnabled(!dirty_.empty());
        revert_->setEnabled(!dirty_.empty());
        if (!dirty_.empty()) status_->setText(QString(T("Изменено: %1")).arg(dirty_.size()));
    }

    void save() {
        if (!file_ || dirty_.empty()) return;
        try {
            for (auto& [idx, v] : dirty_) setConfigValue(*file_, idx, v);
            saveConfigFile(*file_);
        } catch (const std::exception& e) {
            QMessageBox::warning(this, T("Конфиги модов"), T("Не удалось сохранить: ") + qs(e.what()));
            return;
        }
        dirty_.clear();
        updateFooter();
        const bool running = GameLog::instance().isRunning(qs(inst_->name));
        status_->setText(running ? T("Сохранено. Игра запущена — изменения вступят в силу после перезапуска.")
                                 : T("Сохранено"));
    }

    fs::path full_;
    QString rel_;
    const Instance* inst_;
    bool built_ = false;
    QPushButton* header_ = nullptr;
    QLabel* arrow_ = nullptr;
    QWidget* body_ = nullptr;
    QVBoxLayout* bodyLayout_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* save_ = nullptr;
    QPushButton* revert_ = nullptr;
    std::unique_ptr<ConfigFile> file_;
    std::map<size_t, std::string> dirty_;
};

}

ConfigPage::ConfigPage(Launcher& launcher, Instance* inst, QWidget* parent) : QWidget(parent), L(launcher), inst_(inst) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(8);

    auto* head = new QHBoxLayout;
    count_ = makeLabel(T("Конфиги модов"), "h2");
    filter_ = new QLineEdit;
    filter_->setPlaceholderText(T("Фильтр..."));
    filter_->setClearButtonEnabled(true);
    filter_->setFixedWidth(220);
    auto* refresh = new QPushButton(T("Обновить"));
    auto* folder = new QPushButton(T("Папка config"));
    head->addWidget(count_, 1);
    head->addWidget(filter_);
    head->addWidget(refresh);
    head->addWidget(folder);
    root->addLayout(head);
    auto* hint = makeLabel(T("Нажмите на файл, чтобы раскрыть его настройки. Изменения применятся при следующем запуске игры."),
                           "small");
    hint->setWordWrap(true);
    root->addWidget(hint);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    listHost_ = new QWidget;
    listLayout_ = new QVBoxLayout(listHost_);
    listLayout_->setContentsMargins(0, 0, 6, 0);
    listLayout_->setSpacing(6);
    empty_ = makeLabel("", "muted");
    empty_->setWordWrap(true);
    listLayout_->addWidget(empty_);
    listLayout_->addStretch();
    scroll->setWidget(listHost_);
    root->addWidget(scroll, 1);

    connect(filter_, &QLineEdit::textChanged, this, [this] { applyFilter(); });
    connect(refresh, &QPushButton::clicked, this, [this] { reload(); });
    connect(folder, &QPushButton::clicked, this, [this] {
        const fs::path dir = configDir(*inst_);
        fs::create_directories(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(qpath(dir)));
    });
}

void ConfigPage::ensureLoaded() {
    if (!loaded_) reload();
}

void ConfigPage::reload() {
    loaded_ = true;
    for (QWidget* c : cards_) c->deleteLater();
    cards_.clear();
    const auto files = listConfigFiles(*inst_);
    const fs::path dir = configDir(*inst_);
    int pos = 1;
    for (const auto& rel : files) {
        auto* card = new FileCard(dir / rel, QString::fromStdWString(rel.generic_wstring()), inst_);
        listLayout_->insertWidget(pos++, card);
        cards_.push_back(card);
    }
    count_->setText(QString(T("Конфиги модов: %1")).arg(files.size()));
    empty_->setText(T("Пока нет конфигов. Они появятся в папке config после первого запуска игры с модами."));
    empty_->setVisible(files.empty());
    applyFilter();
}

void ConfigPage::applyFilter() {
    const QString f = filter_->text().trimmed();
    for (QWidget* c : cards_) {
        auto* card = static_cast<FileCard*>(c);
        card->setVisible(f.isEmpty() || card->relPath().contains(f, Qt::CaseInsensitive));
    }
}
