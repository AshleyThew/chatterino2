// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QLineEdit>
#include <QWidget>

namespace chatterino {

class YouTubeLoginPage : public QWidget
{
public:
    YouTubeLoginPage();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void startLogin();

    struct {
        QLineEdit *clientID = nullptr;
        QLineEdit *clientSecret = nullptr;
    } ui;
};

}  // namespace chatterino
