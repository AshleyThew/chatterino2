// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/dialogs/OAuthLoginSession.hpp"

#include <QUrl>

#include <variant>

class QJsonObject;

namespace chatterino {

/// Logs in to Kick through the browser.
class KickAuthSession : public OAuthLoginSession
{
    Q_OBJECT

public:
    struct ClientSecret {
        QString value;
        bool operator==(const ClientSecret &other) const = default;
    };
    struct PublicProxyRef {
        QString value;
        bool operator==(const PublicProxyRef &other) const = default;
    };
    using SecretOrProxy = std::variant<ClientSecret, PublicProxyRef>;

    struct Credentials {
        QString clientID;
        SecretOrProxy secretOrProxy;
        bool operator==(const Credentials &other) const = default;
    };

    /// This needs to be registered in the Kick app, so the port is fixed. Only
    /// one session can listen at a time.
    static const QString REDIRECT_URL;
    static constexpr uint16_t SERVER_PORT = 38275;

    KickAuthSession(Credentials credentials, QObject *parent);

    const Credentials &credentials() const;

    QUrl authorizeURL() const;

protected:
    void requestToken(const QUrlQuery &redirect) override;

private:
    void getAuthenticatedUser(const QJsonObject &tokenData);
    QUrl applySecretAndProxy(QUrlQuery &query) const;

    Credentials credentials_;
    QByteArray codeVerifier_;
};

}  // namespace chatterino
