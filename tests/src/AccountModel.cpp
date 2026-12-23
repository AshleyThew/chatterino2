// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "controllers/accounts/AccountModel.hpp"

#include "controllers/accounts/AccountController.hpp"
#include "providers/kick/KickAccount.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/youtube/YouTubeAccount.hpp"
#include "Test.hpp"

#include <QStringList>

#include <algorithm>
#include <array>
#include <memory>
#include <numeric>

using namespace chatterino;

namespace {

std::shared_ptr<TwitchAccount> twitchAccount(const QString &name)
{
    return std::make_shared<TwitchAccount>(name, "", "", "id-" + name);
}

std::shared_ptr<KickAccount> kickAccount(const QString &name, uint64_t id = 1)
{
    return std::make_shared<KickAccount>(
        KickAccountData{.username = name, .userID = id});
}

std::shared_ptr<YouTubeAccount> youtubeAccount(const QString &name)
{
    return std::make_shared<YouTubeAccount>(
        YouTubeAccountData{.channelID = "UC" + name, .title = name});
}

/// The displayed rows from top to bottom. Headers are wrapped in brackets.
QStringList rows(const AccountModel &model)
{
    QStringList out;
    for (int i = 0; i < model.rowCount({}); i++)
    {
        auto index = model.index(i, 0);
        auto text = model.data(index, Qt::DisplayRole).toString();
        bool isHeader = !model.flags(index).testFlag(Qt::ItemIsSelectable);
        out.append(isHeader ? '[' + text + ']' : text);
    }
    return out;
}

template <typename T>
void remove(SignalVector<std::shared_ptr<T>> &accounts,
            const std::shared_ptr<T> &account)
{
    ASSERT_TRUE(accounts.removeFirstMatching([&](const auto &item) {
        return item == account;
    }));
}

}  // namespace

TEST(AccountModel, loadedBeforeModelIsCreated)
{
    AccountController accounts;
    accounts.twitch.accounts.insert(twitchAccount("same"));
    accounts.kick.accounts.insert(kickAccount("same"));
    accounts.youtube.accounts.insert(youtubeAccount("same"));

    std::unique_ptr<AccountModel> model(accounts.createModel(nullptr));
    ASSERT_EQ(rows(*model), QStringList({"[Kick]", "same", "[Twitch]", "same",
                                         "[YouTube]", "same"}));
}

TEST(AccountModel, addKickAfterTwitch)
{
    AccountController accounts;
    accounts.twitch.accounts.insert(twitchAccount("t"));
    std::unique_ptr<AccountModel> model(accounts.createModel(nullptr));
    ASSERT_EQ(rows(*model), QStringList({"[Twitch]", "t"}));

    accounts.kick.accounts.insert(kickAccount("k"));
    ASSERT_EQ(rows(*model), QStringList({"[Kick]", "k", "[Twitch]", "t"}));
}

TEST(AccountModel, addTwitchAfterKick)
{
    AccountController accounts;
    accounts.kick.accounts.insert(kickAccount("k"));
    std::unique_ptr<AccountModel> model(accounts.createModel(nullptr));

    accounts.twitch.accounts.insert(twitchAccount("t"));
    ASSERT_EQ(rows(*model), QStringList({"[Kick]", "k", "[Twitch]", "t"}));
}

TEST(AccountModel, addSecondAccountOfProvider)
{
    AccountController accounts;
    accounts.kick.accounts.insert(kickAccount("k1", 1));
    accounts.twitch.accounts.insert(twitchAccount("t"));
    std::unique_ptr<AccountModel> model(accounts.createModel(nullptr));

    // sorted to the end of its category (right before the next header)
    accounts.kick.accounts.insert(kickAccount("k2", 2));
    ASSERT_EQ(rows(*model),
              QStringList({"[Kick]", "k1", "k2", "[Twitch]", "t"}));
}

TEST(AccountModel, removeLastAccountOfProvider)
{
    AccountController accounts;
    auto twitch = twitchAccount("t");
    auto kick = kickAccount("k");
    auto youtube = youtubeAccount("y");
    accounts.twitch.accounts.insert(twitch);
    std::unique_ptr<AccountModel> model(accounts.createModel(nullptr));
    accounts.youtube.accounts.insert(youtube);
    accounts.kick.accounts.insert(kick);

    // through the model (as done by the "Remove" button)
    ASSERT_EQ(rows(*model), QStringList({"[Kick]", "k", "[Twitch]", "t",
                                         "[YouTube]", "y"}));
    ASSERT_TRUE(model->removeRow(3));
    ASSERT_TRUE(accounts.twitch.accounts.empty());
    ASSERT_EQ(rows(*model), QStringList({"[Kick]", "k", "[YouTube]", "y"}));

    // through the account managers
    remove(accounts.kick.accounts, kick);
    ASSERT_EQ(rows(*model), QStringList({"[YouTube]", "y"}));

    accounts.twitch.accounts.insert(twitch);
    ASSERT_EQ(rows(*model), QStringList({"[Twitch]", "t", "[YouTube]", "y"}));

    remove(accounts.youtube.accounts, youtube);
    remove(accounts.twitch.accounts, twitch);
    ASSERT_EQ(rows(*model), QStringList());
}

// Add and remove two accounts per provider in every possible order.
TEST(AccountModel, everyOrder)
{
    const std::array names{"k1", "k2", "t1", "t2", "y1", "y2"};
    const std::array headers{"[Kick]", "[Twitch]", "[YouTube]"};

    std::array<size_t, 6> order{};
    std::iota(order.begin(), order.end(), 0);

    do
    {
        AccountController accounts;
        std::unique_ptr<AccountModel> model(accounts.createModel(nullptr));

        const std::array kick{kickAccount("k1", 1), kickAccount("k2", 2)};
        const std::array twitch{twitchAccount("t1"), twitchAccount("t2")};
        const std::array youtube{youtubeAccount("y1"), youtubeAccount("y2")};

        std::array<bool, 6> present{};
        auto expected = [&] {
            QStringList out;
            for (size_t i = 0; i < names.size(); i++)
            {
                bool first = i % 2 == 0 || !present[i - 1];
                if (present[i])
                {
                    if (first)
                    {
                        out.append(headers[i / 2]);
                    }
                    out.append(names[i]);
                }
            }
            return out;
        };

        for (auto i : order)
        {
            switch (i / 2)
            {
                case 0:
                    accounts.kick.accounts.insert(kick[i % 2]);
                    break;
                case 1:
                    accounts.twitch.accounts.insert(twitch[i % 2]);
                    break;
                default:
                    accounts.youtube.accounts.insert(youtube[i % 2]);
                    break;
            }
            present[i] = true;
            ASSERT_EQ(rows(*model), expected());
        }

        for (auto i : order)
        {
            switch (i / 2)
            {
                case 0:
                    remove(accounts.kick.accounts, kick[i % 2]);
                    break;
                case 1:
                    remove(accounts.twitch.accounts, twitch[i % 2]);
                    break;
                default:
                    remove(accounts.youtube.accounts, youtube[i % 2]);
                    break;
            }
            present[i] = false;
            ASSERT_EQ(rows(*model), expected());
        }
    } while (std::ranges::next_permutation(order).found);
}
