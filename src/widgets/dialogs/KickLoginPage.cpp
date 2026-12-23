#include "widgets/dialogs/KickLoginPage.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/kick/KickAccount.hpp"
#include "providers/kick/KickAuthProxy.hpp"
#include "widgets/dialogs/KickAuthSession.hpp"

#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpressionValidator>
#include <QSpacerItem>
#include <QString>
#include <QStringBuilder>

#include <array>
#include <span>
#include <utility>

using namespace Qt::Literals;

namespace {

using namespace chatterino;

using PublicProxy = kick::AuthProxy;

std::span<const PublicProxy> publicProxies()
{
    static const std::array value{kick::buildAuthProxy()};
    return value;
}

QString troubleshooting()
{
    return u"<b>Troubleshooting</b>"
           "<ul>"
           "<li><b>Port "_s %
           QString::number(KickAuthSession::SERVER_PORT) %
           u" is in use</b>: Close other login windows or apps using it and "
           "press <b>Start</b> again.</li>"
           "<li><b>The login link stopped working</b>: Press <b>Start</b> "
           "again to get a new one.</li>"
           "</ul>"_s;
}

QString proxyInstructions(const PublicProxy &proxy)
{
    return u"<ol>"
           "<li>Press <b>Start</b>.</li>"
           "<li>Log in to Kick in the browser and approve the "
           "permissions.</li>"
           "<li>Keep this window open until the browser says you can close the "
           "tab.</li>"
           "</ol>"
           "<b>What the proxy does</b><br>"
           "Kick requires a client secret, which a desktop app can't keep "
           "secret. The login and later token refreshes go through <a "
           "href=\""_s %
           proxy.baseURL.toHtmlEscaped() % u"\">" % proxy.name.toHtmlEscaped() %
           u"</a>, which adds the secret and passes them on to Kick. It "
           "doesn't store your data.<br><br>" %
           troubleshooting();
}

QString customInstructions()
{
    return u"<ol>"
           "<li>Enable two-factor authentication on your Kick account.</li>"
           "<li>Open <a "
           "href=\"https://kick.com/settings/developer\">kick.com/settings/"
           "developer</a> and create an app.<br>"
           "Redirect URL (exactly): <b><code>"_s %
           KickAuthSession::REDIRECT_URL %
           // Keep this in sync with the scopes in KickAuthSession
           u"</code></b><br>"
           "Scopes:"
           "<ul>"
           "<li>Read user information</li>"
           "<li>Read channel information</li>"
           "<li>Update channel information</li>"
           "<li>Write to chat feed</li>"
           "<li>Execute moderation actions for moderators</li>"
           "<li>Execute moderation actions on chat messages</li>"
           "</ul></li>"
           "<li>Paste the client ID and secret below and press "
           "<b>Start</b>.</li>"
           "<li>Log in to Kick in the browser and approve the permissions. "
           "Keep this window open until the browser says you can close the "
           "tab.</li>"
           "</ol>" %
           troubleshooting();
}

}  // namespace

namespace chatterino {

KickLoginPage::KickLoginPage()
    : OAuthLoginPage(u"Kick"_s)
{
    static const QRegularExpression nonEmptyRe{u".+"_s};

    auto *root = new QFormLayout(this);
    this->ui.layout = root;

    this->ui.methodCombo = new QComboBox;
    for (const auto &proxy : publicProxies())
    {
        this->ui.methodCombo->addItem(u"Public proxy (" % proxy.name % ')',
                                      QVariant::fromValue(&proxy));
    }
    this->ui.methodCombo->addItem(u"Custom (local)"_s);
    root->addRow(this->ui.methodCombo);

    this->ui.topLabel = new QLabel();
    this->ui.topLabel->setWordWrap(true);
    this->ui.topLabel->setOpenExternalLinks(true);
    this->ui.topLabel->setTextInteractionFlags(Qt::TextBrowserInteraction);
    root->addRow(this->ui.topLabel);
    this->addInstructions(root);
    root->addItem(
        new QSpacerItem(0, 10, QSizePolicy::Minimum, QSizePolicy::Fixed));

    this->ui.clientID = new QLineEdit;
    this->ui.clientID->setPlaceholderText("ABCD123");
    this->ui.clientID->setValidator(
        new QRegularExpressionValidator(nonEmptyRe, this));
    root->addRow("Client ID:", this->ui.clientID);

    this->ui.clientSecret = new QLineEdit;
    this->ui.clientSecret->setPlaceholderText("12345abcd");
    this->ui.clientSecret->setEchoMode(QLineEdit::Password);
    this->ui.clientSecret->setValidator(
        new QRegularExpressionValidator(nonEmptyRe, this));
    root->addRow("Client Secret:", this->ui.clientSecret);

    auto currentAccount = getApp()->getAccounts()->kick.current();
    if (!currentAccount->isAnonymous())
    {
        this->ui.clientID->setText(currentAccount->clientID());
        this->ui.clientSecret->setText(currentAccount->clientSecret());
        auto proxy = currentAccount->publicProxy();
        if (!proxy.isEmpty())
        {
            int idx = this->ui.methodCombo->findText(proxy);
            if (idx > 0 && idx != this->ui.methodCombo->count() - 1)
            {
                this->ui.methodCombo->setCurrentIndex(idx);
            }
        }
        else
        {
            this->ui.methodCombo->setCurrentIndex(
                this->ui.methodCombo->count() - 1);
        }
    }
    else
    {
        this->ui.methodCombo->setCurrentIndex(
            QRandomGenerator::global()->bounded(this->ui.methodCombo->count() -
                                                1));
    }

    root->addItem(
        new QSpacerItem(0, 10, QSizePolicy::Minimum, QSizePolicy::Fixed));

    auto *startButton = new QPushButton("Start");
    root->addRow(startButton);
    QObject::connect(startButton, &QPushButton::clicked, this,
                     &KickLoginPage::startLogin);

    this->addLoginRows(root);

    QObject::connect(this->ui.methodCombo, &QComboBox::currentIndexChanged,
                     this, &KickLoginPage::refreshState);

    this->refreshState();
}

void KickLoginPage::startLogin()
{
    const auto *proxy =
        this->ui.methodCombo->currentData().value<const PublicProxy *>();

    if (!proxy && (!this->ui.clientID->hasAcceptableInput() ||
                   !this->ui.clientSecret->hasAcceptableInput()))
    {
        return;
    }
    KickAuthSession::Credentials credentials{
        .clientID = this->ui.clientID->text(),
        .secretOrProxy =
            KickAuthSession::ClientSecret{this->ui.clientSecret->text()},
    };
    if (proxy)
    {
        credentials = {
            .clientID = proxy->clientID,
            .secretOrProxy = KickAuthSession::PublicProxyRef{proxy->baseURL},
        };
    }

    // Links from the current session stay valid if nothing changed.
    const auto *current = qobject_cast<KickAuthSession *>(this->session());
    if (!current || current->credentials() != credentials)
    {
        // The old session must be gone before creating a new one, because they
        // use the same port.
        this->cancelLogin();
        auto *session = new KickAuthSession(std::move(credentials), this);
        if (!session->isListening())
        {
            this->setStatus(
                u"Port " % QString::number(KickAuthSession::SERVER_PORT) %
                u" is in use \u2014 close other login windows or apps using it "
                u"and try again");
            delete session;
            return;
        }
        this->setSession(session);
    }
    this->openBrowser();
}

QUrl KickLoginPage::authorizeURL()
{
    const auto *session = qobject_cast<KickAuthSession *>(this->session());
    if (!session)
    {
        return {};
    }
    return session->authorizeURL();
}

void KickLoginPage::refreshState()
{
    constexpr int rowTopSpacer = 4;
    constexpr int rowClientID = 5;
    constexpr int rowClientSecret = 6;

    const auto *proxy =
        this->ui.methodCombo->currentData().value<const PublicProxy *>();
    if (!proxy)
    {
        // Local, client secret
        this->ui.topLabel->setText(
            u"Log in with your own Kick developer app. Your logins go directly "
            "to Kick without a proxy."_s);
        this->setInstructions(customInstructions());
        this->ui.layout->setRowVisible(rowTopSpacer, true);
        this->ui.layout->setRowVisible(rowClientID, true);
        this->ui.layout->setRowVisible(rowClientSecret, true);
    }
    else
    {
        this->ui.topLabel->setText(
            u"Authentication will be done through <a href=\"" % proxy->baseURL %
            u"\">" % proxy->name %
            u"</a>. "
            "This proxy will not save your data.<br>"
            "It is required, because Kick does not provide a suitable OAuth "
            "flow for local chat clients like Chatterino.");
        this->setInstructions(proxyInstructions(*proxy));
        this->ui.layout->setRowVisible(rowTopSpacer, false);
        this->ui.layout->setRowVisible(rowClientID, false);
        this->ui.layout->setRowVisible(rowClientSecret, false);
    }
    this->setInstructionsExpanded(!proxy &&
                                  this->ui.clientID->text().isEmpty());
    this->ensureFits();
}

}  // namespace chatterino
