#include "AccountsDialog.h"

#include <QApplication>
#include <QCoreApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSettings>
#include <QTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <algorithm>
#include <atomic>
#include <memory>

#include "Async.h"
#include "Common.h"
#include "Skins.h"

static QString accountKey(const Account& a) { return a.typeName().c_str() + QString(":") + qs(a.uuid); }

int selectedAccountIndex(Launcher& L) {
    if (L.accounts.accounts.empty()) return -1;
    QSettings s("Slac", "SlacLauncher");
    const QString key = s.value("account").toString();
    for (size_t i = 0; i < L.accounts.accounts.size(); i++)
        if (accountKey(L.accounts.accounts[i]) == key) return static_cast<int>(i);
    return 0;
}

void setSelectedAccount(Launcher& L, int index) {
    if (index < 0 || index >= static_cast<int>(L.accounts.accounts.size())) return;
    QSettings s("Slac", "SlacLauncher");
    s.setValue("account", accountKey(L.accounts.accounts[static_cast<size_t>(index)]));
}

namespace {

    QWidget* makeAccountRow(const Account& a, const QPixmap& avatar, bool primary) {
        auto* w = new QWidget;
        w->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(10, 8, 12, 8);
        h->setSpacing(12);

        auto* av = new QLabel;
        av->setPixmap(avatar);
        av->setFixedSize(40, 40);
        h->addWidget(av);

        auto* v = new QVBoxLayout;
        v->setSpacing(1);
        auto* name = new QLabel(qs(a.username));
        QFont f = name->font();
        f.setBold(true);
        f.setPointSize(11);
        name->setFont(f);
        v->addWidget(name);
        v->addWidget(makeLabel(accountTypeLabel(a.type), "muted"));
        h->addLayout(v, 1);

        if (primary) h->addWidget(makeLabel(T("Основной"), "chip"));
        return w;
    }

    struct SmallDialog {
        QDialog* dlg;
        QVBoxLayout* body;
        QHBoxLayout* buttons;
        explicit SmallDialog(QWidget* parent, const QString& title, const QString& hint) {
            dlg = new QDialog(parent);
            dlg->setWindowTitle(title);
            dlg->setMinimumWidth(460);
            auto* root = new QVBoxLayout(dlg);
            root->setContentsMargins(26, 22, 26, 20);
            root->setSpacing(12);
            root->addWidget(makeLabel(title, "h2"));
            if (!hint.isEmpty()) {
                auto* h = makeLabel(hint, "muted");
                h->setWordWrap(true);
                root->addWidget(h);
            }
            body = new QVBoxLayout;
            body->setSpacing(8);
            root->addLayout(body);
            buttons = new QHBoxLayout;
            buttons->addStretch();
            root->addSpacing(6);
            root->addLayout(buttons);
        }
    };

}

AccountsDialog::AccountsDialog(Launcher& launcher, QWidget* parent) : QDialog(parent), L(launcher) {
    setWindowTitle(T("Аккаунты"));
    resize(620, 560);
    setMinimumSize(560, 480);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(26, 22, 26, 20);
    root->setSpacing(14);

    root->addWidget(makeLabel(T("Аккаунты"), "title"));
    root->addWidget(makeLabel(T("Выберите аккаунт, под которым запускается игра, или добавьте новый."), "muted"));

    auto* add = new QHBoxLayout;
    add->setSpacing(8);
    auto* bMs = new QPushButton(T("+  Войти через Microsoft"));
    bMs->setProperty("variant", "primary");
    auto* bOffline = new QPushButton(T("+  Офлайн"));
    auto* bEly = new QPushButton("+  Ely.by");
    if (L.msClientId().empty()) {
        bMs->setText(T("Microsoft  —  скоро"));
        bMs->setProperty("variant", "");
        bMs->setEnabled(false);
        bMs->setToolTip(T("Вход через Microsoft появится, когда приложение лаунчера будет одобрено Mojang.\n"
            "Пока можно играть с Ely.by или офлайн-аккаунтом."));
    }
    for (auto* b : { bMs, bOffline, bEly }) {
        b->setMinimumHeight(40);
        add->addWidget(b);
    }
    root->addLayout(add);

    list_ = new QListWidget;
    root->addWidget(list_, 1);

    auto* bottom = new QHBoxLayout;
    primaryBtn_ = new QPushButton(T("Сделать основным"));
    removeBtn_ = new QPushButton(T("Удалить"));
    removeBtn_->setProperty("variant", "danger");
    auto* close = new QPushButton(T("Закрыть"));
    close->setProperty("variant", "primary");
    close->setMinimumWidth(110);
    bottom->addWidget(primaryBtn_);
    bottom->addWidget(removeBtn_);
    bottom->addStretch();
    bottom->addWidget(close);
    root->addLayout(bottom);

    connect(bOffline, &QPushButton::clicked, this, [this] { addOffline(); });
    connect(bEly, &QPushButton::clicked, this, [this] { addEly(); });
    connect(bMs, &QPushButton::clicked, this, [this] { addMicrosoft(); });
    connect(primaryBtn_, &QPushButton::clicked, this, [this] { makePrimary(); });
    connect(removeBtn_, &QPushButton::clicked, this, [this] { removeSelected(); });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(list_, &QListWidget::itemDoubleClicked, this, [this] { makePrimary(); });
    connect(list_, &QListWidget::currentRowChanged, this, [this] {
        const bool has = currentRow() >= 0;
        primaryBtn_->setEnabled(has);
        removeBtn_->setEnabled(has);
        });

    reload();
    ensureSkins(L, this, [this] { reload(); });
}

int AccountsDialog::currentRow() const {
    auto* it = list_->currentItem();
    return it ? it->data(Qt::UserRole).toInt() : -1;
}

void AccountsDialog::reload() {
    const int primary = selectedAccountIndex(L);
    list_->clear();
    for (size_t i = 0; i < L.accounts.accounts.size(); i++) {
        auto* item = new QListWidgetItem(list_);
        item->setData(Qt::UserRole, static_cast<int>(i));
        item->setSizeHint(QSize(0, 62));
        list_->setItemWidget(item, makeAccountRow(L.accounts.accounts[i], accountAvatar(L, L.accounts.accounts[i], 40),
            static_cast<int>(i) == primary));
    }
    if (primary >= 0) list_->setCurrentRow(primary);
    const bool has = !L.accounts.accounts.empty();
    primaryBtn_->setEnabled(has);
    removeBtn_->setEnabled(has);
}

void AccountsDialog::addOrReplace(const Account& a) {
    int pos = -1;
    for (size_t i = 0; i < L.accounts.accounts.size(); i++) {
        const Account& e = L.accounts.accounts[i];
        if (e.type == a.type && e.uuid == a.uuid) pos = static_cast<int>(i);
    }
    if (pos >= 0) {
        L.accounts.accounts[static_cast<size_t>(pos)] = a;
    }
    else {
        L.accounts.accounts.push_back(a);
        pos = static_cast<int>(L.accounts.accounts.size()) - 1;
    }
    L.accounts.save();
    setSelectedAccount(L, pos);
    reload();
    ensureSkins(L, this, [this] { reload(); });
}

void AccountsDialog::makePrimary() {
    const int row = currentRow();
    if (row < 0) return;
    setSelectedAccount(L, row);
    reload();
}

void AccountsDialog::removeSelected() {
    const int row = currentRow();
    if (row < 0) return;
    const Account& a = L.accounts.accounts[static_cast<size_t>(row)];
    const auto answer = QMessageBox::question(
        this, T("Удалить аккаунт"), T("Удалить аккаунт «") + qs(a.username) + "» (" + accountTypeLabel(a.type) + ")?",
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;
    L.accounts.accounts.erase(L.accounts.accounts.begin() + row);
    L.accounts.save();
    reload();
}

void AccountsDialog::addOffline() {
    SmallDialog sd(this, T("Офлайн-аккаунт"),
        T("Пароль не нужен. Подходит для одиночной игры и серверов без проверки лицензии."));
    auto* nick = new QLineEdit;
    nick->setPlaceholderText(T("Игровой ник (3–16 символов: латиница, цифры, _)"));
    nick->setValidator(new QRegularExpressionValidator(QRegularExpression("[A-Za-z0-9_]{0,16}"), nick));
    sd.body->addWidget(nick);

    auto* cancel = new QPushButton(T("Отмена"));
    auto* ok = new QPushButton(T("Добавить"));
    ok->setProperty("variant", "primary");
    ok->setEnabled(false);
    sd.buttons->addWidget(cancel);
    sd.buttons->addWidget(ok);

    connect(nick, &QLineEdit::textChanged, sd.dlg, [nick, ok] { ok->setEnabled(nick->text().size() >= 3); });
    connect(nick, &QLineEdit::returnPressed, ok, &QPushButton::click);
    connect(cancel, &QPushButton::clicked, sd.dlg, &QDialog::reject);
    connect(ok, &QPushButton::clicked, sd.dlg, &QDialog::accept);

    if (sd.dlg->exec() == QDialog::Accepted) addOrReplace(loginOffline(ss(nick->text())));
    delete sd.dlg;
}

void AccountsDialog::addEly() {
    const bool web = elyOAuthConfigured();
    SmallDialog sd(this, T("Аккаунт Ely.by"),
        web ? T("Нажмите «Войти через браузер»: откроется сайт Ely.by. Войдите там и подтвердите вход — "
                "лаунчер сам добавит аккаунт.")
            : T("Войдите логином (или e-mail) и паролем от Ely.by. Если включена двухфакторная "
                "защита, введите пароль в формате  пароль:код."));

    QPushButton* browserBtn = nullptr;
    QLabel* webStatus = nullptr;
    QPushButton* passwordLink = nullptr;
    QWidget* passwordBox = new QWidget;
    auto* pv = new QVBoxLayout(passwordBox);
    pv->setContentsMargins(0, 0, 0, 0);
    pv->setSpacing(8);
    if (web) {
        browserBtn = new QPushButton(T("Войти через браузер"));
        browserBtn->setProperty("variant", "primary");
        browserBtn->setMinimumHeight(42);
        webStatus = makeLabel("", "small");
        webStatus->setWordWrap(true);
        passwordLink = new QPushButton(T("Войти логином и паролем"));
        passwordLink->setFlat(true);
        passwordLink->setCursor(Qt::PointingHandCursor);
        setThemedStyle(passwordLink, "QPushButton { border: none; background: transparent; color: #8b9bff; text-align: left; padding: 2px 0; }");
        sd.body->addWidget(browserBtn);
        sd.body->addWidget(webStatus);
        sd.body->addWidget(passwordLink);
        passwordBox->hide();
    }
    sd.body->addWidget(passwordBox);

    auto* login = new QLineEdit;
    login->setPlaceholderText(T("Логин или e-mail"));
    auto* pass = new QLineEdit;
    pass->setPlaceholderText(T("Пароль"));
    pass->setEchoMode(QLineEdit::Password);
    auto* error = makeLabel("", "error");
    error->setWordWrap(true);
    error->hide();
    auto* progress = new QProgressBar;
    progress->setRange(0, 0);
    progress->setTextVisible(false);
    progress->hide();
    pv->addWidget(login);
    pv->addWidget(pass);
    sd.body->addWidget(error);
    sd.body->addWidget(progress);

    auto* cancel = new QPushButton(T("Отмена"));
    auto* ok = new QPushButton(T("Войти"));
    ok->setProperty("variant", "primary");
    sd.buttons->addWidget(cancel);
    sd.buttons->addWidget(ok);
    ok->setVisible(!web);

    auto result = std::make_shared<Account>();
    QDialog* dlg = sd.dlg;

    if (web) {
        connect(passwordLink, &QPushButton::clicked, dlg, [passwordBox, passwordLink, ok, login] {
            passwordBox->show();
            passwordLink->hide();
            ok->show();
            login->setFocus();
        });

        const QString state = qs(randomHex(16));
        const ElyPkce pkce = elyMakePkce();
        auto servers = std::make_shared<std::vector<QTcpServer*>>();
        auto stopServers = [servers] {
            for (auto* s : *servers) s->close();
        };
        auto finish = [this, dlg, error, progress, browserBtn, webStatus, result, pkce](const std::string& code) {
            webStatus->setText(T("Вход подтверждён. Получаю данные аккаунта..."));
            progress->show();
            browserBtn->setEnabled(false);
            runAsync(
                dlg, [code, result, pkce]() { *result = loginElyByOAuth(code, pkce.verifier); },
                [dlg, error, progress, browserBtn, webStatus](const QString& err) {
                    progress->hide();
                    browserBtn->setEnabled(true);
                    dlg->raise();
                    dlg->activateWindow();
                    QApplication::alert(dlg);
                    if (!err.isEmpty()) {
                        webStatus->clear();
                        error->setText(err);
                        error->show();
                        return;
                    }
                    dlg->accept();
                });
        };
        auto onConnection = [dlg, state, stopServers, finish, webStatus, error](QTcpServer* server) {
            while (QTcpSocket* sock = server->nextPendingConnection()) {
                connect(sock, &QTcpSocket::readyRead, dlg, [sock, state, stopServers, finish, webStatus, error] {
                    const QByteArray req = sock->peek(8192);
                    if (!req.contains("\r\n")) return;
                    sock->readAll();
                    const QList<QByteArray> parts = req.left(req.indexOf("\r\n")).split(' ');
                    const QUrl url(QStringLiteral("http://localhost") + QString::fromLatin1(parts.size() > 1 ? parts[1] : QByteArray("/")));
                    const QUrlQuery q(url);
                    const bool ours = url.path() == "/ely";
                    const QString code = q.queryItemValue("code"), st = q.queryItemValue("state"),
                                  err = q.queryItemValue("error");
                    const bool success = ours && !code.isEmpty() && st == state;

                    const QString title = success ? T("Вход выполнен") : T("Вход не выполнен");
                    const QString text = success ? T("Можно закрыть эту вкладку и вернуться в Slac Launcher.")
                                                 : T("Вернитесь в Slac Launcher и попробуйте ещё раз.");
                    const QByteArray html =
                        QString("<!doctype html><html><head><meta charset=\"utf-8\"><title>Slac Launcher</title>"
                                "<style>body{background:#0d0f15;color:#eef1f8;font-family:Segoe UI,Arial,sans-serif;"
                                "display:flex;align-items:center;justify-content:center;height:100vh;margin:0}"
                                "div{background:#151821;border:1px solid #252a39;border-radius:18px;padding:36px 48px;"
                                "text-align:center}h1{margin:0 0 10px;font-size:26px}p{color:#aab4cb;margin:0}</style>"
                                "</head><body><div><h1>%1</h1><p>%2</p></div></body></html>")
                            .arg(title.toHtmlEscaped(), text.toHtmlEscaped())
                            .toUtf8();
                    sock->write((ours ? QByteArray("HTTP/1.1 200 OK\r\n") : QByteArray("HTTP/1.1 404 Not Found\r\n")) +
                                "Content-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: " +
                                QByteArray::number(html.size()) + "\r\n\r\n" + html);
                    sock->disconnectFromHost();
                    if (!ours) return;

                    if (success) {
                        stopServers();
                        finish(ss(code));
                    } else if (!err.isEmpty()) {
                        webStatus->clear();
                        error->setText(err == "access_denied" ? T("Вход отменён на сайте Ely.by.")
                                                              : QStringLiteral("Ely.by: ") + err);
                        error->show();
                    }
                });
                connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        };
        connect(browserBtn, &QPushButton::clicked, dlg, [dlg, servers, state, pkce, onConnection, webStatus, error] {
            error->hide();
            if (servers->empty() || !std::any_of(servers->begin(), servers->end(), [](QTcpServer* s) { return s->isListening(); })) {
                for (auto* s : *servers) s->deleteLater();
                servers->clear();
                for (const QHostAddress& addr : {QHostAddress(QHostAddress::LocalHost)}) {
                    auto* s = new QTcpServer(dlg);
                    if (s->listen(addr, static_cast<quint16>(kElyRedirectPort))) {
                        connect(s, &QTcpServer::newConnection, dlg, [s, onConnection] { onConnection(s); });
                        servers->push_back(s);
                    } else {
                        s->deleteLater();
                    }
                }
                if (servers->empty()) {
                    error->setText(QString(T("Порт %1 занят — закройте другую копию лаунчера и попробуйте ещё раз."))
                                       .arg(kElyRedirectPort));
                    error->show();
                    return;
                }
            }
            QDesktopServices::openUrl(QUrl(qs(elyAuthorizeUrl(ss(state), pkce.challenge))));
            webStatus->setText(T("Браузер открыт. Войдите на Ely.by и подтвердите вход — аккаунт добавится сам."));
        });
    }
    auto doLogin = [this, dlg, login, pass, error, progress, ok, result]() {
        if (login->text().trimmed().isEmpty() || pass->text().isEmpty()) {
            error->setText(T("Введите логин и пароль."));
            error->show();
            return;
        }
        error->hide();
        progress->show();
        for (QWidget* w : { static_cast<QWidget*>(login), static_cast<QWidget*>(pass), static_cast<QWidget*>(ok) })
            w->setEnabled(false);
        const std::string u = ss(login->text().trimmed()), p = ss(pass->text());
        runAsync(
            dlg, [u, p, result]() { *result = loginElyBy(u, p); },
            [dlg, login, pass, error, progress, ok, result](const QString& err) {
                progress->hide();
                for (QWidget* w : { static_cast<QWidget*>(login), static_cast<QWidget*>(pass), static_cast<QWidget*>(ok) })
                    w->setEnabled(true);
                if (!err.isEmpty()) {
                    error->setText(err);
                    error->show();
                    return;
                }
                dlg->accept();
            });
        };
    connect(ok, &QPushButton::clicked, dlg, doLogin);
    connect(pass, &QLineEdit::returnPressed, dlg, doLogin);
    connect(login, &QLineEdit::returnPressed, pass, [pass] { pass->setFocus(); });
    connect(cancel, &QPushButton::clicked, dlg, &QDialog::reject);

    if (dlg->exec() == QDialog::Accepted) addOrReplace(*result);
    delete dlg;
}

void AccountsDialog::addMicrosoft() {
    const std::string clientId = L.msClientId();
    if (clientId.empty()) {
        QMessageBox::information(
            this, "Microsoft",
            T("Для входа через Microsoft нужен ID приложения (Client ID) из Azure.\n"
            "Впишите его в «Настройки» → «Microsoft Client ID» и повторите попытку.\n\n"
            "Чтобы вход работал сразу, без настройки (как в Prism), вставьте свой ID в "
            "kBuiltinMsClientId в файле launcher.hpp."));
        return;
    }

    SmallDialog sd(this, T("Вход через Microsoft"),
        T("1. Страница входа откроется сама (или нажмите кнопку ниже).\n"
        "2. Вставьте код — он уже скопирован.\n"
        "3. Подтвердите вход в свой аккаунт Minecraft."));
    auto* code = makeLabel("· · · · · · · ·", "code");
    code->setAlignment(Qt::AlignCenter);
    code->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* status = makeLabel(T("Получаю код..."), "muted");
    status->setAlignment(Qt::AlignCenter);
    status->setWordWrap(true);
    auto* expiry = makeLabel("", "small");
    expiry->setAlignment(Qt::AlignCenter);
    auto* error = makeLabel("", "error");
    error->setWordWrap(true);
    error->hide();
    auto* progress = new QProgressBar;
    progress->setRange(0, 0);
    progress->setTextVisible(false);
    sd.body->addWidget(code);
    sd.body->addWidget(status);
    sd.body->addWidget(expiry);
    sd.body->addWidget(error);
    sd.body->addWidget(progress);

    auto* cancel = new QPushButton(T("Отмена"));
    auto* copyOpen = new QPushButton(T("Копировать код и открыть страницу"));
    copyOpen->setProperty("variant", "primary");
    copyOpen->setEnabled(false);
    sd.buttons->addWidget(cancel);
    sd.buttons->addWidget(copyOpen);

    QDialog* dlg = sd.dlg;
    auto urlState = std::make_shared<QString>();
    auto codeState = std::make_shared<QString>();
    auto result = std::make_shared<Account>();
    auto cancelFlag = std::make_shared<std::atomic<bool>>(false);
    auto remaining = std::make_shared<int>(0);
    QPointer<QDialog> guard(dlg);

    auto* timer = new QTimer(dlg);
    timer->setInterval(1000);
    connect(timer, &QTimer::timeout, dlg, [remaining, expiry] {
        if (*remaining > 0) (*remaining)--;
        expiry->setText(QString(T("Код действителен ещё %1:%2"))
            .arg(*remaining / 60)
            .arg(*remaining % 60, 2, 10, QChar('0')));
        });

    connect(copyOpen, &QPushButton::clicked, dlg, [urlState, codeState] {
        QApplication::clipboard()->setText(*codeState);
        QDesktopServices::openUrl(QUrl(*urlState));
        });
    connect(cancel, &QPushButton::clicked, dlg, &QDialog::reject);
    connect(dlg, &QDialog::finished, dlg, [cancelFlag] { *cancelFlag = true; });

    runAsync(
        dlg,
        [clientId, result, guard, urlState, codeState, code, status, expiry, copyOpen, remaining, timer,
        cancelFlag]() {
            *result = loginMicrosoft(
                clientId,
                [=](const std::string& url, const std::string& c, int expiresIn) {
                    const QString qurl = qs(url), qcode = qs(c);
                    QMetaObject::invokeMethod(
                        QCoreApplication::instance(),
                        [=]() {
                            if (!guard) return;
                            *urlState = qurl;
                            *codeState = qcode;
                            *remaining = expiresIn;
                            code->setText(qcode);
                            status->setText(T("Код скопирован. Вставьте его на странице Microsoft и подтвердите вход."));
                            expiry->setText(QString(T("Код действителен ещё %1:%2"))
                                .arg(expiresIn / 60)
                                .arg(expiresIn % 60, 2, 10, QChar('0')));
                            copyOpen->setEnabled(true);
                            timer->start();
                            QApplication::clipboard()->setText(qcode);
                            QDesktopServices::openUrl(QUrl(qurl));
                        },
                        Qt::QueuedConnection);
                },
                cancelFlag.get());
        },
        [dlg, error, progress, status, expiry, timer, result](const QString& err) {
            progress->hide();
            timer->stop();
            if (!err.isEmpty()) {
                status->setText(T("Не удалось войти"));
                expiry->clear();
                error->setText(err);
                error->show();
                return;
            }
            dlg->accept();
        });

    if (dlg->exec() == QDialog::Accepted) addOrReplace(*result);
    delete dlg;
}