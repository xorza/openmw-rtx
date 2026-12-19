#include "jailscreen.hpp"

#include <algorithm>
#include <cstdint>

#include <MyGUI_Delegate.h>
#include <MyGUI_ScrollBar.h>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/luamanager.hpp>
#include <apps/openmw/mwbase/mechanicsmanager.hpp>
#include <apps/openmw/mwbase/windowmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwmechanics/actorutil.hpp>
#include <apps/openmw/mwmechanics/creaturestats.hpp>
#include <apps/openmw/mwworld/class.hpp>

#include "mode.hpp"

namespace MWGui
{
    JailScreen::JailScreen()
        : WindowBase("openmw_jail_screen.layout")
        , mDays(1)
        , mDaysServed(0)
        , mBarProgress(0)
        , mFadeTimeRemaining(0)
    {
        getWidget(mProgressBar, "ProgressBar");

        mTimeAdvancer.eventProgressChanged += MyGUI::newDelegate(this, &JailScreen::onJailProgressChanged);

        center();
    }

    void JailScreen::goToJail(std::int32_t days)
    {
        mDays = days;
        mDaysServed = 0;
        mBarProgress = 0;

        MWBase::Environment::get().getWindowManager()->fadeScreenOut(0.5);
        mFadeTimeRemaining = 0.5;

        setVisible(false);
        mProgressBar->setScrollRange(100 + 1);
        mProgressBar->setScrollPosition(0);
        mProgressBar->setTrackSize(0);
    }

    void JailScreen::onFrame(float dt)
    {
        if (mFadeTimeRemaining > 0)
        {
            updateFadeOut(dt);
            return;
        }

        mTimeAdvancer.onFrame(dt);

        // Serve a day per frame so that scripts see every day pass
        if (mDaysServed < mDays)
            serveDay();

        updateProgressBar();

        if (mDaysServed == mDays && !mTimeAdvancer.isRunning())
            onJailFinished();
    }

    void JailScreen::updateFadeOut(float dt)
    {
        mFadeTimeRemaining -= dt;

        if (mFadeTimeRemaining <= 0)
        {
            MWWorld::Ptr player = MWMechanics::getPlayer();
            MWBase::Environment::get().getWorld()->teleportToClosestMarker(
                player, ESM::RefId::stringRefId("prisonmarker"));
            MWBase::Environment::get().getWindowManager()->fadeScreenOut(
                0.f); // override fade-in caused by cell transition

            setVisible(true);
            mTimeAdvancer.run(100);
        }
    }

    void JailScreen::onJailProgressChanged(std::int32_t cur, std::int32_t total)
    {
        mBarProgress = static_cast<float>(cur) / static_cast<float>(total);
    }

    void JailScreen::updateProgressBar()
    {
        // At a day per frame, a long sentence can take longer than the bar (over 100 days at 60 FPS, fewer at lower
        // FPS). The bar then follows the days served instead of its timer.
        const float progress = std::min(mBarProgress, static_cast<float>(mDaysServed) / static_cast<float>(mDays));

        mProgressBar->setScrollPosition(0);
        mProgressBar->setTrackSize(static_cast<std::int32_t>(progress * 100.f
            / static_cast<float>(mProgressBar->getScrollRange()) * static_cast<float>(mProgressBar->getLineSize())));
    }

    void JailScreen::serveDay()
    {
        MWWorld::Ptr player = MWMechanics::getPlayer();

        MWBase::Environment::get().getMechanicsManager()->rest(24, true);
        MWBase::Environment::get().getWorld()->advanceTime(24);

        // We should not worsen corprus when in prison
        player.getClass().getCreatureStats(player).getActiveSpells().skipWorsenings(24);

        ++mDaysServed;
    }

    void JailScreen::onJailFinished()
    {
        MWBase::Environment::get().getWindowManager()->removeGuiMode(MWGui::GM_Jail);
        MWBase::Environment::get().getWindowManager()->fadeScreenIn(0.5);

        MWWorld::Ptr player = MWMechanics::getPlayer();
        MWBase::Environment::get().getLuaManager()->jailTimeServed(player, mDays);
    }
}
