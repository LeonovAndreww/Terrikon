// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <optional>
namespace terrikon
{
struct Diagnostics
{
    static Diagnostics *instance() { static Diagnostics diagnostics; return &diagnostics; }
    bool journal = false;
    bool journalEnabled() const { return journal; }
    void setJournalEnabled(bool on) { journal = on; }
    bool hangs = true;
    std::optional<bool> crashes = true;
    bool readOnly = false;
    bool hangDumpsEnabled() const { return hangs; }
    void setHangDumpsEnabled(bool on) { hangs = on; }
    std::optional<bool> crashDumpsEnabled() const { return crashes; }
    bool setCrashDumpsEnabled(bool on)
    {
        if (!readOnly)
            crashes = on;
        return !readOnly;
    }
    bool clearJournals() { return true; }
};
}
