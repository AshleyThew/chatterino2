// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "controllers/accounts/AccountController.hpp"
#include "mocks/BaseApplication.hpp"
#include "Test.hpp"
#include "widgets/dialogs/KickAuthSession.hpp"
#include "widgets/dialogs/LoginDialog.hpp"
#include "widgets/dialogs/YouTubeAuthSession.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <functional>
#include <memory>

using namespace chatterino;
using namespace Qt::Literals;

namespace {

constexpr int TIMEOUT_MS = 5000;

/// Wait for a condition while processing events
bool waitUntil(const std::function<bool()> &condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition())
    {
        if (timer.elapsed() > TIMEOUT_MS)
        {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return true;
}

/// Send a request like a browser would.
/// @returns The full response, or an empty string if the connection was refused
QByteArray get(uint16_t port, const QString &target)
{
    QTcpSocket socket;
    socket.connectToHost(u"127.0.0.1"_s, port);
    if (!waitUntil([&] {
            return socket.state() == QAbstractSocket::ConnectedState ||
                   socket.error() != QAbstractSocket::UnknownSocketError;
        }) ||
        socket.state() != QAbstractSocket::ConnectedState)
    {
        return {};
    }
    socket.write("GET " + target.toUtf8() +
                 " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    waitUntil([&] {
        return socket.state() == QAbstractSocket::UnconnectedState;
    });
    return socket.readAll();
}

/// Connecting to a closed port is slow on Windows, so this binds it instead.
bool isFree(uint16_t port)
{
    return QTcpServer().listen(QHostAddress::LocalHost, port);
}

QString queryItem(const QUrl &url, const QString &key)
{
    return QUrlQuery(url).queryItemValue(key, QUrl::FullyDecoded);
}

/// Doesn't use the network (other than listening)
class TestSession : public OAuthLoginSession
{
public:
    TestSession(uint16_t port = 0)
        : OAuthLoginSession(u"Test"_s, port, u"good"_s, nullptr)
    {
        QObject::connect(this, &OAuthLoginSession::failed, this,
                         [this](const QString &error) {
                             this->errors.append(error);
                         });
        QObject::connect(this, &OAuthLoginSession::statusChanged, this,
                         [this](const QString &status) {
                             this->statuses.append(status);
                         });
    }

    using OAuthLoginSession::fail;

    QStringList codes;
    QStringList errors;
    QStringList statuses;

protected:
    void requestToken(const QUrlQuery &redirect) override
    {
        this->codes.append(redirect.queryItemValue(u"code"_s));
    }
};

/// Records URLs instead of opening them in the browser
class URLRecorder : public QObject
{
    Q_OBJECT

public:
    URLRecorder()
    {
        QDesktopServices::setUrlHandler(u"https"_s, this, "openURL");
        QDesktopServices::setUrlHandler(u"http"_s, this, "openURL");
    }
    ~URLRecorder() override
    {
        QDesktopServices::unsetUrlHandler(u"https"_s);
        QDesktopServices::unsetUrlHandler(u"http"_s);
    }
    Q_DISABLE_COPY_MOVE(URLRecorder)

    QList<QUrl> urls;

public Q_SLOTS:
    void openURL(const QUrl &url)
    {
        this->urls.append(url);
    }
};

class MockApplication : public mock::BaseApplication
{
public:
    AccountController *getAccounts() override
    {
        return &this->accounts;
    }

    AccountController accounts;
};

QPushButton *findButton(QWidget *parent, const QString &text)
{
    for (auto *button : parent->findChildren<QPushButton *>())
    {
        if (button->text() == text)
        {
            return button;
        }
    }
    return nullptr;
}

class OAuthLoginDialog : public ::testing::Test
{
protected:
    void SetUp() override
    {
        // Closing the dialog must not stop the event loop of the tests.
        QApplication::setQuitOnLastWindowClosed(false);

        this->app = std::make_unique<MockApplication>();
        this->dialog = std::make_unique<LoginDialog>(nullptr);
        for (auto *widget : this->dialog->findChildren<QWidget *>())
        {
            if (auto *page = dynamic_cast<YouTubeLoginPage *>(widget))
            {
                this->youtube = page;
            }
            else if (auto *kickPage = dynamic_cast<KickLoginPage *>(widget))
            {
                this->kick = kickPage;
            }
        }
        ASSERT_NE(this->youtube, nullptr);
        ASSERT_NE(this->kick, nullptr);
        this->dialog->show();
    }

    void TearDown() override
    {
        this->dialog.reset();
        this->app.reset();
        QApplication::setQuitOnLastWindowClosed(true);
    }

    static QLineEdit *findInput(QWidget *page, const QString &placeholder)
    {
        for (auto *input : page->findChildren<QLineEdit *>())
        {
            if (input->placeholderText().contains(placeholder))
            {
                return input;
            }
        }
        return nullptr;
    }

    static bool showsStatus(QWidget *page, const QString &text)
    {
        const auto labels = page->findChildren<QLabel *>();
        return std::ranges::any_of(labels, [&](const auto *label) {
            return label->text().contains(text);
        });
    }

    /// Close the dialog and press a button in the prompt.
    /// @returns The text of the prompt (empty if there was none)
    QString closeAndPress(const QString &buttonText)
    {
        QString text;
        QTimer::singleShot(0, this->dialog.get(), [&] {
            auto *prompt = this->dialog->findChild<QMessageBox *>();
            if (!prompt)
            {
                return;
            }
            text = prompt->text();
            if (auto *button = findButton(prompt, buttonText))
            {
                button->click();
            }
            else
            {
                prompt->reject();
            }
        });
        this->dialog->close();
        QCoreApplication::processEvents();
        return text;
    }

    std::unique_ptr<MockApplication> app;
    URLRecorder browser;
    std::unique_ptr<LoginDialog> dialog;
    YouTubeLoginPage *youtube = nullptr;
    KickLoginPage *kick = nullptr;
};

}  // namespace

TEST(OAuthLoginSession, strayRequestsAndWrongState)
{
    TestSession session;
    ASSERT_TRUE(session.isListening());
    ASSERT_NE(session.port(), 0);

    ASSERT_TRUE(get(session.port(), u"/favicon.ico"_s).contains(" 404 "));
    ASSERT_TRUE(
        get(session.port(), u"/?state=bad&code=abc"_s).contains(" 400 "));
    ASSERT_TRUE(
        get(session.port(), u"/?state=bad&error=x"_s).contains(" 400 "));
    ASSERT_TRUE(get(session.port(), u"/?code=abc"_s).contains(" 400 "));
    ASSERT_TRUE(get(session.port(), u"/?state=good"_s).contains(" 400 "));
    ASSERT_TRUE(session.codes.isEmpty());
    ASSERT_TRUE(session.errors.isEmpty());

    // None of these stop the server
    const auto res = get(session.port(), u"/?state=good&code=abc"_s);
    ASSERT_TRUE(res.contains(" 200 "));
    ASSERT_TRUE(res.contains("You can close this tab"));
    ASSERT_EQ(session.codes, QStringList{u"abc"_s});
}

TEST(OAuthLoginSession, retryAfterFailure)
{
    TestSession session;
    const auto port = session.port();

    const auto res = get(port, u"/?state=good&error=access_denied"_s);
    ASSERT_TRUE(res.contains(" 200 "));
    ASSERT_TRUE(res.contains("Return to Chatterino"));
    ASSERT_EQ(session.errors, QStringList{u"The login was denied."_s});
    ASSERT_FALSE(session.isRequestingToken());

    // The code is only used once, even if the page is reloaded
    get(port, u"/?state=good&code=a"_s);
    get(port, u"/?state=good&code=a"_s);
    ASSERT_EQ(session.codes, QStringList{u"a"_s});
    ASSERT_TRUE(session.isRequestingToken());

    // An old tab doesn't interrupt this
    get(port, u"/?state=good&error=access_denied"_s);
    ASSERT_EQ(session.errors.size(), 1);
    ASSERT_TRUE(session.isRequestingToken());

    session.fail(u"Oh no"_s);
    ASSERT_EQ(session.errors.size(), 2);
    get(port, u"/?state=good&code=b"_s);
    ASSERT_EQ(session.codes, (QStringList{u"a"_s, u"b"_s}));
    ASSERT_EQ(session.port(), port);

    // The code must not be shown
    ASSERT_EQ(session.statuses,
              (QStringList{u"Logging in..."_s, u"Logging in..."_s}));
}

TEST(OAuthLoginSession, listensUntilDestroyed)
{
    auto session = std::make_unique<TestSession>();
    const auto port = session->port();
    ASSERT_FALSE(get(port, u"/"_s).isEmpty());

    // The port can only be used once
    {
        TestSession other(port);
        ASSERT_FALSE(other.isListening());
        ASSERT_FALSE(other.listenError().isEmpty());
    }
    ASSERT_FALSE(get(port, u"/"_s).isEmpty());

    session.reset();
    ASSERT_TRUE(get(port, u"/"_s).isEmpty());

    // It's available immediately
    TestSession next(port);
    ASSERT_TRUE(next.isListening());
}

TEST(YouTubeAuthSession, authorizeURL)
{
    YouTubeAuthSession session(
        {.clientID = u"my-id"_s, .clientSecret = u"my-secret"_s}, nullptr);
    ASSERT_TRUE(session.isListening());

    const auto url = session.authorizeURL({});
    ASSERT_EQ(url.host(), u"accounts.google.com"_s);
    ASSERT_EQ(queryItem(url, u"client_id"_s), u"my-id"_s);
    ASSERT_TRUE(url.toString(QUrl::FullyEncoded)
                    .contains(u"prompt=select_account%20consent"));
    ASSERT_EQ(queryItem(url, u"redirect_uri"_s),
              u"http://127.0.0.1:%1"_s.arg(session.port()));
    ASSERT_FALSE(queryItem(url, u"state"_s).isEmpty());
    ASSERT_FALSE(QUrlQuery(url).hasQueryItem(u"login_hint"_s));
    ASSERT_FALSE(url.toString().contains(u"my-secret"));

    const auto hinted = session.authorizeURL(u"me+tag@example.com"_s);
    ASSERT_EQ(queryItem(hinted, u"login_hint"_s), u"me+tag@example.com"_s);
    ASSERT_TRUE(hinted.toString(QUrl::FullyEncoded)
                    .contains(u"prompt=select_account%20consent"));
    for (const auto &key : {u"redirect_uri"_s, u"state"_s, u"code_challenge"_s})
    {
        ASSERT_EQ(queryItem(hinted, key), queryItem(url, key)) << key;
    }

    // Different sessions don't share anything
    YouTubeAuthSession other({.clientID = u"my-id"_s, .clientSecret = {}},
                             nullptr);
    const auto otherURL = other.authorizeURL({});
    for (const auto &key : {u"redirect_uri"_s, u"state"_s, u"code_challenge"_s})
    {
        ASSERT_NE(queryItem(otherURL, key), queryItem(url, key)) << key;
    }
}

TEST_F(OAuthLoginDialog, youtubeReusesSession)
{
    auto *clientID = findInput(this->youtube, u"googleusercontent"_s);
    auto *hint = findInput(this->youtube, u"@gmail.com"_s);
    auto *start = findButton(this->youtube, u"Start"_s);
    auto *open = findButton(this->youtube, u"Open browser"_s);
    auto *cancel = findButton(this->youtube, u"Cancel login"_s);
    ASSERT_TRUE(clientID && hint && start && open && cancel);
    ASSERT_FALSE(open->isEnabled());
    ASSERT_FALSE(cancel->isEnabled());

    clientID->setText(u"first"_s);
    start->click();
    ASSERT_EQ(this->browser.urls.size(), 1);
    ASSERT_TRUE(this->youtube->hasLoginInProgress());
    ASSERT_TRUE(open->isEnabled());
    const auto first = this->browser.urls[0];
    const auto port = QUrl(queryItem(first, u"redirect_uri"_s)).port();
    ASSERT_TRUE(showsStatus(
        this->youtube, u"Waiting for Google on 127.0.0.1:%1."_s.arg(port)));

    // Same credentials -> same session, but with the new hint
    hint->setText(u"me@example.com"_s);
    start->click();
    open->click();
    ASSERT_EQ(this->browser.urls.size(), 3);
    for (const auto &url : {this->browser.urls[1], this->browser.urls[2]})
    {
        ASSERT_EQ(queryItem(url, u"state"_s), queryItem(first, u"state"_s));
        ASSERT_EQ(queryItem(url, u"redirect_uri"_s),
                  queryItem(first, u"redirect_uri"_s));
        ASSERT_EQ(queryItem(url, u"login_hint"_s), u"me@example.com"_s);
    }

    // An error in the browser can be retried
    get(port, u"/?error=access_denied&state="_s + queryItem(first, u"state"_s));
    ASSERT_TRUE(
        showsStatus(this->youtube, u"You can try again with the same link."_s));
    ASSERT_TRUE(this->youtube->hasLoginInProgress());

    // Different credentials -> new session
    clientID->setText(u"second"_s);
    start->click();
    ASSERT_EQ(this->browser.urls.size(), 4);
    ASSERT_NE(queryItem(this->browser.urls[3], u"state"_s),
              queryItem(first, u"state"_s));
    ASSERT_TRUE(isFree(port));

    const auto secondPort =
        QUrl(queryItem(this->browser.urls[3], u"redirect_uri"_s)).port();
    cancel->click();
    ASSERT_FALSE(this->youtube->hasLoginInProgress());
    ASSERT_FALSE(open->isEnabled());
    ASSERT_TRUE(showsStatus(this->youtube, u"Login cancelled."_s));
    ASSERT_TRUE(isFree(secondPort));

    // There's nothing to ask for anymore
    ASSERT_EQ(this->closeAndPress(u"Keep waiting"_s), QString());
    ASSERT_FALSE(this->dialog->isVisible());
}

TEST_F(OAuthLoginDialog, askBeforeClosing)
{
    findInput(this->youtube, u"googleusercontent"_s)->setText(u"id"_s);
    findButton(this->youtube, u"Start"_s)->click();
    ASSERT_TRUE(this->youtube->hasLoginInProgress());

    ASSERT_EQ(this->closeAndPress(u"Keep waiting"_s),
              u"A YouTube login is still waiting for the browser. Closing "
              "this window cancels it."_s);
    ASSERT_TRUE(this->dialog->isVisible());
    ASSERT_TRUE(this->youtube->hasLoginInProgress());

    // Closing the prompt keeps waiting as well
    ASSERT_NE(this->closeAndPress(u"(none)"_s), QString());
    ASSERT_TRUE(this->dialog->isVisible());
    ASSERT_TRUE(this->youtube->hasLoginInProgress());

    ASSERT_NE(this->closeAndPress(u"Cancel login"_s), QString());
    ASSERT_FALSE(this->dialog->isVisible());
    ASSERT_FALSE(this->youtube->hasLoginInProgress());
}

TEST_F(OAuthLoginDialog, finishWhileAsking)
{
    findInput(this->youtube, u"googleusercontent"_s)->setText(u"id"_s);
    findButton(this->youtube, u"Start"_s)->click();
    auto *session = this->youtube->findChild<YouTubeAuthSession *>();
    ASSERT_NE(session, nullptr);

    QTimer::singleShot(0, session, [session] {
        session->succeeded();
    });
    this->dialog->close();
    ASSERT_FALSE(this->youtube->hasLoginInProgress());
    ASSERT_FALSE(this->dialog->isVisible());
}

TEST_F(OAuthLoginDialog, finish)
{
    findInput(this->youtube, u"googleusercontent"_s)->setText(u"id"_s);
    findButton(this->youtube, u"Start"_s)->click();
    auto *session = this->youtube->findChild<YouTubeAuthSession *>();
    ASSERT_NE(session, nullptr);

    session->succeeded();
    ASSERT_FALSE(this->youtube->hasLoginInProgress());
    ASSERT_FALSE(this->dialog->isVisible());
}

TEST_F(OAuthLoginDialog, kick)
{
    auto *start = findButton(this->kick, u"Start"_s);
    ASSERT_NE(start, nullptr);

    {
        // Occupy the port
        TestSession other(KickAuthSession::SERVER_PORT);
        if (!other.isListening())
        {
            GTEST_SKIP() << "The port is used by another application";
        }
        start->click();
        // The instructions mention this error as well
        ASSERT_TRUE(showsStatus(this->kick, u"Port 38275 is in use \u2014"_s));
        ASSERT_FALSE(this->kick->hasLoginInProgress());
        ASSERT_TRUE(this->browser.urls.isEmpty());
    }

    start->click();
    start->click();
    ASSERT_EQ(this->browser.urls.size(), 2);
    ASSERT_EQ(this->browser.urls[0], this->browser.urls[1]);
    const auto url = this->browser.urls[0];
    ASSERT_EQ(url.host(), u"id.kick.com"_s);
    ASSERT_EQ(queryItem(url, u"redirect_uri"_s), u"http://localhost:38275"_s);
    ASSERT_EQ(this->kick->findChildren<KickAuthSession *>().size(), 1);
    ASSERT_TRUE(showsStatus(this->kick, u"Waiting for Kick on "_s));

    // The browser is connected when the session gets replaced
    get(KickAuthSession::SERVER_PORT, u"/favicon.ico"_s);
    auto *method = this->kick->findChild<QComboBox *>();
    ASSERT_NE(method, nullptr);
    method->setCurrentIndex(method->count() - 1);
    findInput(this->kick, u"ABCD123"_s)->setText(u"id"_s);
    findInput(this->kick, u"12345abcd"_s)->setText(u"secret"_s);
    start->click();
    ASSERT_EQ(this->browser.urls.size(), 3);
    ASSERT_NE(queryItem(this->browser.urls[2], u"state"_s),
              queryItem(url, u"state"_s));
    ASSERT_FALSE(this->browser.urls[2].toString().contains(u"secret"));
    ASSERT_EQ(this->kick->findChildren<KickAuthSession *>().size(), 1);

    ASSERT_EQ(this->closeAndPress(u"Cancel login"_s),
              u"A Kick login is still waiting for the browser. Closing this "
              "window cancels it."_s);
    ASSERT_FALSE(this->dialog->isVisible());
    ASSERT_TRUE(isFree(KickAuthSession::SERVER_PORT));
}

#include "OAuthLogin.moc"
