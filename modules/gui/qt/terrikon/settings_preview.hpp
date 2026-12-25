// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TERRIKON_SETTINGS_PREVIEW_HPP
#define TERRIKON_SETTINGS_PREVIEW_HPP

#include <QFont>
#include <QImage>
#include <QPalette>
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

// Explicit sample text and resolved draft values, with no player reads.
struct SubtitleSettingsPreview
{
    bool enabled = true;
    QString text;
    QFont font;
    int textScale = 100;
    int bottomMargin = 0;
    int outlineThickness = 4;
    QColor foreground{Qt::white};
    QColor outline{Qt::black};
    QColor background{0, 0, 0, 0};
    QColor shadow{0, 0, 0, 128};
};

struct OsdSettingsPreview
{
    bool enabled = true;
    bool showTitle = true;
    int titleTimeoutMs = 5000;
    QString title;
    Qt::Alignment alignment = Qt::AlignHCenter | Qt::AlignBottom;

    // VLC uses different bit values from Qt.
    static Qt::Alignment alignmentFromVlc(int position);
};

struct InterfaceSettingsPreview
{
    QPalette palette; // caller resolves the draft theme and accent
    qreal scale = 1;
    QString label;
};

// Only Off and Bars are previewable. The envelope is synthetic and does
// not model the live source, FFT, cover palette or gradient modes.
struct AudioBarsSettingsPreview
{
    bool enabled = true;
    bool showPeaks = true;
    bool fill = true;
    QColor low{Qt::white};
    QColor high{Qt::white};
};

struct SettingsPreviewResult
{
    enum class Fidelity { None, VlcCpuFilter, Illustrative };
    enum class Error { None, NoVlc, MissingFilter, RenderFailed };

    QImage before, after;
    Fidelity fidelity = Fidelity::None;
    Error error = Error::None;
    quint64 request = 0; // the number of the request it answers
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

    // Each returns the number of the request, or 0 when the model is disabled.
    quint64 request(const VideoFilterPreview &before, const VideoFilterPreview &after);
    quint64 request(const SubtitleSettingsPreview &before, const SubtitleSettingsPreview &after);
    quint64 request(const OsdSettingsPreview &before, const OsdSettingsPreview &after);
    quint64 request(const InterfaceSettingsPreview &before, const InterfaceSettingsPreview &after);
    quint64 request(const AudioBarsSettingsPreview &before, const AudioBarsSettingsPreview &after);
    void cancel();
    // Only if this request is still the newest one and not finished.
    void cancel(quint64 request);

signals:
    void changed();

private:
    using Job = std::function<SettingsPreviewResult(const std::atomic_bool &)>;
    quint64 enqueue(Job job);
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
