#ifndef TERRIKON_COMPATIBILITY_HPP
#define TERRIKON_COMPATIBILITY_HPP

#include <vlc_terrikon_compat.h>

#include <QSettings>
#include <array>

namespace terrikon
{
enum class CompatibilityId { VBoxGL, Win7Raster, RegexpJit, X11Egl, WineDump, Count };

struct CompatibilityRule
{
    const char *id;
    const char *option;
    bool restart;
};

inline constexpr std::array<CompatibilityRule, size_t(CompatibilityId::Count)> compatibilityRules = {{
    {TERRIKON_COMPAT_VBOX_ID, TERRIKON_COMPAT_VBOX_OPT, false},
    {TERRIKON_COMPAT_RASTER_ID, TERRIKON_COMPAT_RASTER_OPT, true},
    {TERRIKON_COMPAT_JIT_ID, TERRIKON_COMPAT_JIT_OPT, true},
    {TERRIKON_COMPAT_EGL_ID, TERRIKON_COMPAT_EGL_OPT, true},
    {TERRIKON_COMPAT_WINE_DUMP_ID, TERRIKON_COMPAT_WINE_DUMP_OPT, true},
}};

class CompatibilityState
{
public:
    bool active(CompatibilityId id) const { return m_active[size_t(id)]; }

    bool setActive(CompatibilityId id, bool value)
    {
        auto &active = m_active[size_t(id)];
        if (active == value)
            return false;
        active = value;
        return true;
    }

    CompatibilityId nextNotice(const QSettings &settings) const
    {
        for (size_t i = 0; i < m_active.size(); ++i)
        {
            if (!m_active[i])
                continue;
            if (!settings.value(noticeKey(CompatibilityId(i)), false).toBool())
                return CompatibilityId(i);
        }
        return CompatibilityId::Count;
    }
    static void markNoticeShown(QSettings &settings, CompatibilityId id)
    {
        if (id != CompatibilityId::Count)
            settings.setValue(noticeKey(id), true);
    }
private:
    static QString noticeKey(CompatibilityId id)
    {
        return QStringLiteral("terrikon-compatibility/notified/") +
               QString::fromLatin1(compatibilityRules[size_t(id)].id);
    }

    std::array<bool, compatibilityRules.size()> m_active {};
};
}
#endif
