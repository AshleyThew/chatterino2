// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "controllers/accounts/AccountController.hpp"
#include "controllers/commands/Command.hpp"
#include "controllers/commands/CommandController.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "mocks/BaseApplication.hpp"
#include "mocks/EmoteController.hpp"
#include "mocks/Logging.hpp"
#include "mocks/TwitchIrcServer.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"
#include "Test.hpp"
#include "widgets/buttons/SvgButton.hpp"
#include "widgets/Window.hpp"

#include <QApplication>
#include <QMouseEvent>

using namespace chatterino;
using namespace Qt::Literals;

namespace {

class MockApplication : public mock::BaseApplication
{
public:
    MockApplication()
        : windowManager(this->args_, this->paths_, this->settings, this->theme,
                        this->fonts)
        , commands(this->paths_)
    {
    }

    HotkeyController *getHotkeys() override
    {
        return &this->hotkeys;
    }

    WindowManager *getWindows() override
    {
        return &this->windowManager;
    }

    AccountController *getAccounts() override
    {
        return &this->accounts;
    }

    CommandController *getCommands() override
    {
        return &this->commands;
    }

    EmoteController *getEmotes() override
    {
        return &this->emotes;
    }

    ITwitchIrcServer *getTwitch() override
    {
        return &this->twitch;
    }

    ILogging *getChatLogger() override
    {
        return &this->logging;
    }

    mock::EmptyLogging logging;
    mock::MockTwitchIrcServer twitch;
    HotkeyController hotkeys;
    WindowManager windowManager;
    AccountController accounts;
    CommandController commands;
    mock::EmoteController emotes;
};

const QString TOOLTIP_OFF = u"Keep window on top"_s;
const QString TOOLTIP_ON = u"Window is kept on top (click to unpin)"_s;

SvgButton *findPinButton(const Window &window)
{
    for (auto *button : window.findChildren<SvgButton *>())
    {
        if (button->toolTip() == TOOLTIP_OFF || button->toolTip() == TOOLTIP_ON)
        {
            return button;
        }
    }
    return nullptr;
}

void click(QWidget *widget)
{
    const QPointF pos = widget->rect().center();
    const auto global = widget->mapToGlobal(pos);
    QMouseEvent press(QEvent::MouseButtonPress, pos, global, Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, pos, global, Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &release);
}

class WindowPinTest : public ::testing::Test
{
public:
    void SetUp() override
    {
        if (!BaseWindow::supportsCustomWindowFrame())
        {
            GTEST_SKIP() << "There's no custom title bar on this platform";
        }
        // The settings are shared between tests
        this->app.settings.windowTopMost = false;
    }

    void TearDown() override
    {
        this->app.settings.windowTopMost = false;
    }

    MockApplication app;
};

}  // namespace

TEST_F(WindowPinTest, ButtonAndSettingAreInSync)
{
    auto &setting = this->app.settings.windowTopMost;
    ASSERT_FALSE(setting.getValue());

    Window window(WindowType::Main, nullptr);
    auto *button = findPinButton(window);
    ASSERT_NE(button, nullptr);
    ASSERT_EQ(button->toolTip(), TOOLTIP_OFF);

    // button -> setting
    click(button);
    ASSERT_TRUE(setting.getValue());
    ASSERT_TRUE(window.isTopMost());
    ASSERT_EQ(button->toolTip(), TOOLTIP_ON);

    click(button);
    ASSERT_FALSE(setting.getValue());
    ASSERT_FALSE(window.isTopMost());
    ASSERT_EQ(button->toolTip(), TOOLTIP_OFF);

    // setting -> button
    setting = true;
    ASSERT_TRUE(window.isTopMost());
    ASSERT_EQ(button->toolTip(), TOOLTIP_ON);

    setting = false;
    ASSERT_FALSE(window.isTopMost());
    ASSERT_EQ(button->toolTip(), TOOLTIP_OFF);
}

TEST_F(WindowPinTest, EnabledAtStartup)
{
    this->app.settings.windowTopMost = true;

    Window window(WindowType::Main, nullptr);
    auto *button = findPinButton(window);
    ASSERT_NE(button, nullptr);
    ASSERT_EQ(button->toolTip(), TOOLTIP_ON);
}

/// "Top most window" in the notebook's menu only changes a single window
TEST_F(WindowPinTest, WindowDiffersFromSetting)
{
    auto &setting = this->app.settings.windowTopMost;

    Window window(WindowType::Main, nullptr);
    auto *button = findPinButton(window);
    ASSERT_NE(button, nullptr);

    window.setTopMost(true);
    ASSERT_FALSE(setting.getValue());
    ASSERT_EQ(button->toolTip(), TOOLTIP_ON);

    click(button);
    ASSERT_FALSE(setting.getValue());
    ASSERT_FALSE(window.isTopMost());
    ASSERT_EQ(button->toolTip(), TOOLTIP_OFF);
}

TEST_F(WindowPinTest, OnlyOnMainWindow)
{
    Window window(WindowType::Popup, nullptr);
    ASSERT_EQ(findPinButton(window), nullptr);
}
