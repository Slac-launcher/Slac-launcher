#include "SettingsDialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QCoreApplication>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <memory>

#include "Common.h"
#include "JavaDialog.h"
#include "QtTranslation.h"
#include "translations.hpp"
#include "mods.hpp"
#include "Async.h"
#include "discord.hpp"

QString SettingsDialog::languageName(const QString& code) const {
    for (const auto& l : availableLanguages(L.root / "translations"))
        if (code == qs(l.code)) return qs(l.name);
    return code;
}

void SettingsDialog::pickLanguage() {
    QDialog dlg(this);
    dlg.setWindowTitle(T("Выберите язык"));
    dlg.setMinimumWidth(320);
    auto* v = new QVBoxLayout(&dlg);
    v->setContentsMargins(20, 18, 20, 16);
    v->addWidget(makeLabel(T("Выберите язык"), "h2"));
    auto* list = new QListWidget;
    for (const auto& l : availableLanguages(L.root / "translations")) {
        auto* it = new QListWidgetItem(qs(l.name), list);
        it->setData(Qt::UserRole, qs(l.code));
        it->setSizeHint(QSize(0, 40));
        if (lang_ == qs(l.code)) list->setCurrentItem(it);
    }
    v->addWidget(list);
    auto* bb = new QDialogButtonBox;
    auto* ok = bb->addButton(T("Выбрать"), QDialogButtonBox::AcceptRole);
    ok->setProperty("variant", "primary");
    bb->addButton(T("Отмена"), QDialogButtonBox::RejectRole);
    v->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(list, &QListWidget::itemActivated, &dlg, &QDialog::accept);
    if (dlg.exec() != QDialog::Accepted || !list->currentItem()) return;
    lang_ = list->currentItem()->data(Qt::UserRole).toString();
    langLabel_->setText(languageName(lang_));
}

SettingsDialog::SettingsDialog(Launcher& launcher, QWidget* parent) : QDialog(parent), L(launcher) {
    setWindowTitle(T("Настройки"));
    setMinimumWidth(560);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(26, 22, 26, 20);
    root->setSpacing(8);
    root->addWidget(makeLabel(T("Настройки"), "title"));
    root->addSpacing(8);

    root->addWidget(makeLabel(T("Язык"), "muted"));
    lang_ = qs(currentLanguage());
    auto* langRow = new QHBoxLayout;
    langLabel_ = new QLabel(languageName(lang_));
    auto* langBtn = new QPushButton(T("Выбрать язык..."));
    langBtn->setProperty("variant", "primary");
    langRow->addWidget(langLabel_, 1);
    langRow->addWidget(langBtn);
    root->addLayout(langRow);
    connect(langBtn, &QPushButton::clicked, this, [this] { pickLanguage(); });
    root->addSpacing(8);

    root->addWidget(makeLabel(T("Путь к Java"), "muted"));
    auto* javaRow = new QHBoxLayout;
    java_ = new QLineEdit(qs(L.cfg.javaPath));
    java_->setPlaceholderText(T("Автоматически — лаунчер сам скачает нужную Java"));
    java_->setClearButtonEnabled(true);
    auto* browse = new QPushButton(T("Обзор..."));
    auto* manage = new QPushButton(T("Установить Java..."));
    manage->setProperty("variant", "primary");
    javaRow->addWidget(java_, 1);
    javaRow->addWidget(browse);
    javaRow->addWidget(manage);
    root->addLayout(javaRow);
    connect(manage, &QPushButton::clicked, this, [this] {
        JavaDialog dlg(L, true, this);
        if (dlg.exec() == QDialog::Accepted && !dlg.selectedPath().isEmpty()) java_->setText(dlg.selectedPath());
    });
    auto* hint = makeLabel(T("Оставьте поле пустым — для каждой версии Minecraft будет выбрана подходящая Java "
                           "(при необходимости скачается). Отдельной сборке можно задать свою Java в её настройках."),
                           "small");
    hint->setWordWrap(true);
    root->addWidget(hint);
    root->addSpacing(8);

    root->addWidget(makeLabel(T("Память для новых сборок"), "muted"));
    memory_ = new QSpinBox;
    memory_->setRange(512, 65536);
    memory_->setSingleStep(256);
    memory_->setSuffix(T(" МБ"));
    memory_->setValue(L.cfg.memoryMb);
    root->addWidget(memory_);
    root->addSpacing(8);

    root->addWidget(makeLabel("Microsoft Client ID", "muted"));
    clientId_ = new QLineEdit(qs(L.cfg.msClientId));
    clientId_->setPlaceholderText(T("ID приложения из Azure (нужен для входа через Microsoft, если не встроен в лаунчер)"));
    root->addWidget(clientId_);
    root->addSpacing(8);

    root->addWidget(makeLabel(T("API-ключ CurseForge"), "muted"));
    const std::string builtinCf = cleanApiKey(kBuiltinCurseForgeKey);
    cfKey_ = new QLineEdit(qs(L.cfg.curseforgeKey));
    cfKey_->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    cfKey_->setPlaceholderText(builtinCf.empty() ? T("Нужен для поиска и установки модов с CurseForge")
                                                 : T("Пусто — используется встроенный ключ"));
    cfKey_->setClearButtonEnabled(true);
    auto* cfRow = new QHBoxLayout;
    auto* cfTest = new QPushButton(T("Проверить ключ"));
    cfRow->addWidget(cfKey_, 1);
    cfRow->addWidget(cfTest);
    root->addLayout(cfRow);
    auto* cfStatus = makeLabel("", "small");
    cfStatus->setWordWrap(true);
    root->addWidget(cfStatus);
    auto updateCfStatus = [this, cfStatus, builtinCf] {
        const std::string own = cleanApiKey(ss(cfKey_->text()));
        auto tail = [](const std::string& k) { return qs(k.size() > 4 ? "…" + k.substr(k.size() - 4) : k); };
        if (!own.empty())
            cfStatus->setText(QString(T("Используется ваш ключ (%1, длина %2).")).arg(tail(own)).arg(own.size()));
        else if (!builtinCf.empty())
            cfStatus->setText(QString(T("Используется встроенный ключ лаунчера (%1, длина %2).")).arg(tail(builtinCf)).arg(builtinCf.size()));
        else
            cfStatus->setText(T("Встроенного ключа нет. Бесплатный ключ: console.curseforge.com → API Keys."));
    };
    updateCfStatus();
    connect(cfKey_, &QLineEdit::textChanged, this, [updateCfStatus] { updateCfStatus(); });
    connect(cfTest, &QPushButton::clicked, this, [this, cfTest, cfStatus, builtinCf] {
        const std::string own = cleanApiKey(ss(cfKey_->text()));
        const std::string key = own.empty() ? builtinCf : own;
        cfTest->setEnabled(false);
        cfStatus->setText(T("Проверяю ключ..."));
        auto res = std::make_shared<std::string>();
        runAsync(
            this, [key, res]() { *res = checkCurseForgeKey(key); },
            [cfTest, cfStatus, res](const QString&) {
                cfTest->setEnabled(true);
                cfStatus->setText(res->empty() ? T("✓ Ключ работает") : QStringLiteral("✗ ") + qs(*res));
            });
    });
    root->addSpacing(8);

    discord_ = new QCheckBox(T("Показывать в Discord, во что вы играете"));
    discord_->setChecked(L.cfg.discordRpc);
    root->addWidget(discord_);
    auto* discordHint = makeLabel(T("Друзья в Discord увидят «В лаунчере» или версию Minecraft и сборку, в которую вы играете, и сколько времени идёт игра."), "small");
    discordHint->setWordWrap(true);
    root->addWidget(discordHint);
    root->addSpacing(8);

    root->addWidget(makeLabel(T("Папка данных: ") + qpath(L.root), "small"));
    root->addSpacing(10);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    auto* cancel = new QPushButton(T("Отмена"));
    auto* ok = new QPushButton(T("Сохранить"));
    ok->setProperty("variant", "primary");
    ok->setMinimumWidth(120);
    buttons->addWidget(cancel);
    buttons->addWidget(ok);
    root->addLayout(buttons);

    connect(browse, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, T("Выберите java"), QString(), T("Java (java.exe javaw.exe java);;Все файлы (*)"));
        if (!f.isEmpty()) java_->setText(f);
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, [this] { save(); });
}

void SettingsDialog::save() {
    const QString java = java_->text().trimmed();
    L.cfg.javaPath = ss(java);
    L.cfg.memoryMb = memory_->value();
    L.cfg.msClientId = ss(clientId_->text().trimmed());
    L.cfg.curseforgeKey = ss(cfKey_->text().trimmed());
    L.cfg.discordRpc = discord_->isChecked();
    DiscordPresence::instance().setEnabled(L.cfg.discordRpc);
    const std::string lang = ss(lang_);
    languageChanged_ = lang != currentLanguage();
    L.cfg.language = lang;
    L.saveConfig();
    if (languageChanged_) {
        setLanguage(lang);
        applyCachedTranslation(L.root / "translations");
        applyQtTranslation(qs(lang));
    }
    accept();
}
