// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/OAuthLoginSession.hpp"

#include "util/HttpServer.hpp"

#include <QStringBuilder>
#include <QUrlQuery>

namespace {

using namespace Qt::Literals;

/// @param message Must not contain anything from the request
QByteArray makePage(const QByteArray &message)
{
    // Don't keep the parameters (e.g. the code) in the browser's history.
    return "<!DOCTYPE html><html><head><title>Chatterino</title></head>"
           "<body><script>history.replaceState(null, '', '/')</script><p>" +
           message + "</p></body></html>";
}

}  // namespace

namespace chatterino {

OAuthLoginSession::OAuthLoginSession(QString serviceName, uint16_t port,
                                     QString state, QObject *parent)
    : QObject(parent)
    , serviceName_(std::move(serviceName))
    , state_(std::move(state))
    , server_(new HttpServer(port, this))
{
    this->server_->setHandler([this](const QString &path) {
        return this->handleRequest(path);
    });
}

bool OAuthLoginSession::isListening() const
{
    return this->port() != 0;
}

uint16_t OAuthLoginSession::port() const
{
    return this->server_->port();
}

QString OAuthLoginSession::listenError() const
{
    return this->server_->errorString();
}

bool OAuthLoginSession::isRequestingToken() const
{
    return this->requestingToken_;
}

void OAuthLoginSession::announceWaiting()
{
    this->statusChanged(u"Waiting for " % this->serviceName_ %
                        u" on 127.0.0.1:" % QString::number(this->port()) %
                        u". Keep this window open until the browser says you "
                        u"can close the tab.");
}

void OAuthLoginSession::fail(const QString &error)
{
    // Allow another attempt
    this->requestingToken_ = false;
    this->failed(error);
}

const QString &OAuthLoginSession::state() const
{
    return this->state_;
}

std::pair<unsigned, QByteArray> OAuthLoginSession::handleRequest(
    const QString &path)
{
    const auto queryIdx = path.indexOf('?');
    if (queryIdx < 0)
    {
        // e.g. /favicon.ico
        return {404, "Not found"_ba};
    }
    const QUrlQuery query(path.mid(queryIdx + 1));

    if (query.queryItemValue(u"state"_s, QUrl::FullyDecoded) != this->state_)
    {
        return {
            400,
            makePage("This login link is no longer valid. Return to "
                     "Chatterino and start the login again."_ba),
        };
    }

    if (query.hasQueryItem(u"error"_s))
    {
        // A reloaded tab must not interrupt a login that's about to complete.
        if (!this->requestingToken_)
        {
            const auto error =
                query.queryItemValue(u"error"_s, QUrl::FullyDecoded);
            this->fail(error == u"access_denied"
                           ? u"The login was denied."_s
                           : QString(u"Failed to log in: " % error));
        }
        return {
            200,
            makePage("The login failed. Return to Chatterino to see what went "
                     "wrong and to try again. You can close this tab."_ba),
        };
    }

    if (query.queryItemValue(u"code"_s).isEmpty())
    {
        return {
            400,
            makePage("The login failed, because the response has no code. "
                     "Return to Chatterino and try again."_ba),
        };
    }

    if (!std::exchange(this->requestingToken_, true))
    {
        this->statusChanged(u"Logging in..."_s);
        this->requestToken(query);
    }

    return {
        200,
        makePage("The login in the browser is complete. You can close this "
                 "tab and return to Chatterino."_ba),
    };
}

}  // namespace chatterino
