// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
namespace terrikon
{
struct Diagnostics
{
    static Diagnostics *instance() { static Diagnostics diagnostics; return &diagnostics; }
    bool journal = false;
    bool journalEnabled() const { return journal; }
    void setJournalEnabled(bool on) { journal = on; }
    bool clearJournals() { return true; }
};
}
