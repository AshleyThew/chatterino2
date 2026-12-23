#pragma once

#include "widgets/dialogs/OAuthLoginPage.hpp"

#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>

namespace chatterino {

class KickLoginPage : public OAuthLoginPage
{
public:
    KickLoginPage();

protected:
    QUrl authorizeURL() override;

private:
    struct {
        QFormLayout *layout = nullptr;
        QLabel *topLabel = nullptr;
        QLineEdit *clientID = nullptr;
        QLineEdit *clientSecret = nullptr;
        QComboBox *methodCombo = nullptr;
    } ui;

    void startLogin();
    void refreshState();
};

}  // namespace chatterino
