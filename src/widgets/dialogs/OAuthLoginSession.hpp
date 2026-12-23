// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

#include <cstdint>
#include <utility>

class QUrlQuery;

namespace chatterino {

class HttpServer;

/// A login attempt that happens in the user's browser.
///
/// The browser gets redirected to a local server once the user is done. This
/// server only listens as long as the session exists.
///
/// Sessions neither open a browser nor show anything. They report through
/// signals.
class OAuthLoginSession : public QObject
{
    Q_OBJECT

public:
    /// @param serviceName Shown to the user (e.g. "Google")
    /// @param port The port to listen on (0 to use any free port)
    /// @param state The `state` parameter from the authorize URL
    OAuthLoginSession(QString serviceName, uint16_t port, QString state,
                      QObject *parent);

    /// If this is false, the session can't be used.
    bool isListening() const;
    /// 0 if the server isn't listening
    uint16_t port() const;
    /// The reason why the server isn't listening
    QString listenError() const;

    /// Did the browser redirect to us, and are we getting the account now?
    bool isRequestingToken() const;

    /// Tell the user that we're waiting for the browser
    void announceWaiting();

Q_SIGNALS:
    void statusChanged(const QString &status);
    /// The login failed. The session can still be used for another attempt.
    void failed(const QString &error);
    /// The account was saved. The session is of no use after this.
    void succeeded();

protected:
    /// Exchange the code in the redirect for a token and save the account. This
    /// must eventually call fail() or emit succeeded().
    virtual void requestToken(const QUrlQuery &redirect) = 0;

    void fail(const QString &error);

    const QString &state() const;

private:
    std::pair<unsigned, QByteArray> handleRequest(const QString &path);

    QString serviceName_;
    QString state_;
    HttpServer *server_;
    bool requestingToken_ = false;
};

}  // namespace chatterino
