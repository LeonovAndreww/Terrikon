// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TERRIKON_SETTINGS_PREVIEW_HPP
#define TERRIKON_SETTINGS_PREVIEW_HPP

#include <QImage>
#include <QObject>
#include <QThreadPool>

#include <atomic>
#include <functional>
#include <memory>

struct vlc_object_t;

namespace terrikon
{

// A draft, not a VLC config object. No filter is instantiated unless asked.
struct VideoFilterPreview
{
    enum class Effect { Off, Adjust, Invert, Sepia };
    Effect effect = Effect::Off;
    double brightness = 1, contrast = 1, hue = 0, saturation = 1, gamma = 1;
    int sepiaIntensity = 120;
};

struct SettingsPreviewResult
{
    enum class Fidelity { None, VlcCpuFilter, Illustrative };
    enum class Error { None, NoVlc, MissingFilter, RenderFailed };

    QImage before, after;
    Fidelity fidelity = Fidelity::None;
    Error error = Error::None;
};

// GUI-thread model; consumes copies of draft options and produces value-owned
// QImages. The VLC parent must outlive this object (including its destructor).
// A new request supersedes the old one; at most one job runs and one waits.
class SettingsPreviewModel final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed FINAL)
    Q_PROPERTY(bool busy READ busy NOTIFY changed FINAL)

public:
    explicit SettingsPreviewModel(vlc_object_t *vlcParent, bool enabled, QObject *parent = nullptr);
    ~SettingsPreviewModel() override;

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    bool busy() const { return m_wanted; }
    SettingsPreviewResult result() const { return m_result; }

    void request(const VideoFilterPreview &before, const VideoFilterPreview &after);
    void cancel();

signals:
    void changed();

private:
    using Job = std::function<SettingsPreviewResult(const std::atomic_bool &)>;
    void enqueue(Job job);
    void startPending();
    void invalidate();

    vlc_object_t *const m_vlcParent;
    QThreadPool m_pool;
    Job m_pending;
    std::shared_ptr<std::atomic_bool> m_cancel;
    SettingsPreviewResult m_result;
    quint64 m_revision = 0;
    bool m_enabled;
    bool m_wanted = false;
};

}

#endif
