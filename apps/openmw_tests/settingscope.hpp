#pragma once

#include <components/settings/settingvalue.hpp>

namespace TestingOpenMW
{
    /// Sets a process-wide setting for a test's scope and puts back the value it found, a failed assertion
    /// included, where a literal written back at a test's end was skipped by one and left for the tests after it.
    template <class T>
    class SettingScope
    {
    public:
        SettingScope(Settings::SettingValue<T>& setting, const T& value)
            : mSetting(setting)
            , mFound(setting.get())
        {
            mSetting.set(value);
        }

        SettingScope(const SettingScope&) = delete;
        SettingScope& operator=(const SettingScope&) = delete;

        ~SettingScope() { mSetting.set(mFound); }

    private:
        Settings::SettingValue<T>& mSetting;
        T mFound;
    };
}
