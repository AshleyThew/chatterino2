// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/youtube/YouTubeCredentials.hpp"
#include "widgets/dialogs/OAuthLoginSession.hpp"

#include <QUrl>

class QJsonObject;

namespace chatterino {

/// Logs in to YouTube through the browser.
///
/// See https://developers.google.com/identity/protocols/oauth2/native-app
class YouTubeAuthSession : public OAuthLoginSession
{
    Q_OBJECT

public:
    YouTubeAuthSession(youtube::ClientCredentials credentials, QObject *parent);

    const youtube::ClientCredentials &credentials() const;

    /// @param loginHint The email of the account to preselect (might be empty)
    QUrl authorizeURL(const QString &loginHint) const;

protected:
    void requestToken(const QUrlQuery &redirect) override;

private:
    void getAuthenticatedUser(const QJsonObject &tokenData);

    youtube::ClientCredentials credentials_;
    QByteArray codeVerifier_;
    QString redirectURL_;
};

}  // namespace chatterino
