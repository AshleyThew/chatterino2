// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/YouTubeAccountSwitchWidget.hpp"

#include "Application.hpp"
#include "common/Common.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/youtube/YouTubeAccount.hpp"
#include "singletons/Settings.hpp"

namespace chatterino {

YouTubeAccountSwitchWidget::YouTubeAccountSwitchWidget(QWidget *parent)
    : QListWidget(parent)
{
    this->managedConnections_.managedConnect(
        getApp()->getAccounts()->youtube.userListUpdated, [this]() {
            this->refreshItems();
            this->refresh();
        });

    this->refreshItems();
    this->refresh();

    QObject::connect(this, &QListWidget::clicked, [this] {
        if (this->selectedItems().isEmpty())
        {
            return;
        }

        // This is empty for the anonymous user
        getApp()->getAccounts()->youtube.currentID =
            this->currentItem()->data(Qt::UserRole).toString();

        std::ignore = getSettings()->requestSave();
    });
}

void YouTubeAccountSwitchWidget::refresh()
{
    QSignalBlocker b(this);

    // Select the currently logged in user
    const auto currentID =
        getApp()->getAccounts()->youtube.current()->channelID();
    for (int i = 0; i < this->count(); ++i)
    {
        if (this->item(i)->data(Qt::UserRole).toString() == currentID)
        {
            this->setCurrentRow(i);
            break;
        }
    }
}

void YouTubeAccountSwitchWidget::refreshItems()
{
    QSignalBlocker b(this);

    this->clear();

    this->addItem(ANONYMOUS_USERNAME_LABEL);

    for (const auto &account : getApp()->getAccounts()->youtube.accounts.raw())
    {
        // Titles aren't unique, so store the ID
        auto *item = new QListWidgetItem(account->toString(), this);
        item->setData(Qt::UserRole, account->channelID());
    }
}

}  // namespace chatterino
