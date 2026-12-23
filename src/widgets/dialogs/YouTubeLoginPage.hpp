// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/dialogs/OAuthLoginPage.hpp"

#include <QLineEdit>

namespace chatterino {

class YouTubeLoginPage : public OAuthLoginPage
{
public:
    YouTubeLoginPage();

protected:
    QUrl authorizeURL() override;

private:
    void startLogin();

    struct {
        QLineEdit *clientID = nullptr;
        QLineEdit *clientSecret = nullptr;
        QLineEdit *loginHint = nullptr;
    } ui;
};

}  // namespace chatterino
