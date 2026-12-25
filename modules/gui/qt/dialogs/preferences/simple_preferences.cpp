/*****************************************************************************
 * simple_preferences.cpp : "Simple preferences"
 ****************************************************************************
 * Copyright (C) 2006-2010 the VideoLAN team
 *
 * Authors: Clément Stenac <zorglub@videolan.org>
 *          Antoine Cellerier <dionoea@videolan.org>
 *          Jean-Baptiste Kempf <jb@videolan.org>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "terrikon/window_theme.hpp"
#include "terrikon/components.hpp"
#include "terrikon/diagnostics.hpp"
#include <QGroupBox>
#include <QBoxLayout>
#include "simple_preferences.hpp"
#include <algorithm>
#include <functional>
#include <iterator>
#include <optional>
#include "interface_additions.hpp"
#include "preferences.hpp"
#include "settings_page_model.hpp"
#include "settings_preview_panel.hpp"
#include "terrikon/settings_preview.hpp"
#include "preferences_widgets.hpp"
#include "dialogs/dialogs_provider.hpp"
#include "maininterface/mainctx.hpp"
#include "style/surface_style_registry.hpp"
#include "surface_style_editor.hpp"
#include "util/accessible_compat_attached.hpp"
#include "util/color_scheme_model.hpp"
#include "util/proxycolumnmodel.hpp"
#include "medialibrary/mlrecentmediamodel.hpp"

#include <vlc_config_cat.h>
#include <vlc_configuration.h>
#include <vlc_aout.h>

#include <QString>
#include <QFont>
#include <QToolButton>
#include <QButtonGroup>
#include <QSignalMapper>
#include <QVBoxLayout>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>

#include <QStyleFactory>
#include <QScreen>
#include <QDir>

#include <QSpinBox>
#include <QCheckBox>
#include <QColorDialog>
#include <QPainter>
#include <QLabel>
#include <QPushButton>
#include <QGridLayout>
#include <QWidget>
#include <QHBoxLayout>
#include "dialogs/preferences/preferences_layout.hpp"
#include <QDialog>
#include <QIcon>
#include <QFileDialog>
#include <QListWidget>
#include <QMessageBox>
#include <QRegularExpression>

#include <cassert>
#include <math.h>
#ifdef _WIN32
#include "dialogs/preferences/windows_associations.hpp"
#include "dialogs/preferences/windows_language.hpp"
#include <QDesktopServices>
#include <QOperatingSystemVersion>
#include <QSettings>
#include <wrl/client.h>
#endif

#define ICON_HEIGHT 48
#define ICON_WIDTH 48

#ifdef _WIN32
# include <vlc_charset.h>
# include <shobjidl.h>
#endif
#include <vlc_modules.h>

static struct {
    const char iso[6];
    const char name[34];

} const language_map[] = {
    { "auto",  N_("Auto") },
    { "en",    "American English" },
    { "ar",    "عربي" },
    { "bn",    "বাংলা" },
    { "pt_BR", "Português Brasileiro" },
    { "en_GB", "British English" },
    { "el",    "Νέα Ελληνικά" },
    { "bg",    "български език" },
    { "ca",    "Català" },
    { "zh_TW", "正體中文" },
    { "cs",    "Čeština" },
    { "cy",    "Cymraeg" },
    { "da",    "Dansk" },
    { "nl",    "Nederlands" },
    { "fi",    "Suomi" },
    { "et",    "eesti keel" },
    { "eu",    "Euskara" },
    { "fr",    "Français" },
    { "ga",    "Gaeilge" },
    { "gd",    "Gàidhlig" },
    { "gl",    "Galego" },
    { "ka",    "ქართული" },
    { "de",    "Deutsch" },
    { "he",    "עברית" },
    { "hr",    "hrvatski" },
    { "hu",    "Magyar" },
    { "hy",    "հայերեն" },
    { "is",    "íslenska" },
    { "id",    "Bahasa Indonesia" },
    { "it",    "Italiano" },
    { "ja",    "日本語" },
    { "ko",    "한국어" },
    { "lt",    "lietuvių" },
    { "mn",    "Монгол хэл" },
    { "ms",    "Melayu" },
    { "nb",    "Bokmål" },
    { "nn",    "Nynorsk" },
    { "kk",    "Қазақ тілі" },
    { "km",    "ភាសាខ្មែរ" },
    { "ne",    "नेपाली" },
    { "oc",    "Occitan" },
    { "fa",    "فارسی" },
    { "pl",    "Polski" },
    { "pt_PT", "Português" },
    { "pa",    "ਪੰਜਾਬੀ" },
    { "ro",    "Română" },
    { "ru",    "Русский" },
    { "zh_CN", "简体中文" },
    { "si",    "සිංහල" },
    { "sr",    "српски" },
    { "sk",    "Slovensky" },
    { "sl",    "slovenščina" },
    { "ckb",   "کوردیی سۆرانی" },
    { "es",    "Español" },
    { "sv",    "Svenska" },
    { "te",    "తెలుగు" },
    { "tr",    "Türkçe" },
    { "uk",    "украї́нська мо́ва" },
    { "vi",    "tiếng Việt" },
    { "wa",    "Walon" }
};

static int getDefaultAudioVolume(const char *aout)
{
    if (!strcmp(aout, "") || !strcmp(aout, "any"))
#ifdef _WIN32
        /* All Windows aouts, that can be selected automatically, handle volume
         * saving. In case of automatic mode, we'll save the last volume for
         * every modules. Therefore, all volumes variable we be the same and we
         * can use the first one (mmdevice). */
        return config_GetFloat("mmdevice-volume") * 100.f + .5f;
#else
        return -1;
#endif

    /* Note: For hysterical raisins, this is sorted by decreasing priority
     * order (then alphabetical order). */
    if (!strcmp(aout, "pulse"))
        return -1;

#ifdef __linux__
    if (!strcmp(aout, "alsa") && module_exists("alsa"))
        return cbrtf(config_GetFloat("alsa-gain")) * 100.f + .5f;
#endif
#ifdef _WIN32
    if (!strcmp(aout, "mmdevice"))
        return config_GetFloat("mmdevice-volume") * 100.f + .5f;
#endif
#ifdef __APPLE__
    if (!strcmp(aout, "auhal") && module_exists("auhal"))
        return (config_GetFloat("auhal-volume") * 100.f + .5f)
                 / AOUT_VOLUME_DEFAULT;
#endif

    if (!strcmp(aout, "jack"))
        return cbrtf(config_GetFloat("jack-gain")) * 100.f + 0.5f;

#ifdef __OS2__
    if (!strcmp(aout, "kai"))
        return cbrtf(config_GetFloat("kai-gain")) * 100.f + .5f;
#endif
#ifdef _WIN32
    if (!strcmp(aout, "waveout"))
        return config_GetFloat("waveout-volume") * 100.f + .5f;
#endif

    return -1;
}

static const char *const cachingOptions[] = {
    "file-caching", "network-caching", "disc-caching", "live-caching"
};

/* "Normal" is the default of each option, the others are shares of it. */
static int64_t cachingFor(const char *option, int policy)
{
    const module_config_t *config = config_FindConfig(option);
    return config ? config->orig.i * policy / CachingNormal : 0;
}

static const QString styleSettingsKey = QStringLiteral("MainWindow/QtStyle");

class PropertyResetter
{
public:
    PropertyResetter(QWidget *control, const char * property)
        : m_control {control}
        , m_property {property}
        , m_initialValue {m_control->property(property)}
    {
    }

    void reset()
    {
        bool success = m_control->setProperty(m_property.data(), m_initialValue);
        vlc_assert(success);
    }

private:
    QWidget *m_control;
    const QByteArray m_property;
    const QVariant m_initialValue;
};

/*********************************************************************
 * The List of categories
 *********************************************************************/
namespace
{
class CategoryButton final : public QToolButton
{
public:
    CategoryButton(const QString &path, QWidget *parent)
        : QToolButton(parent), m_source(path)
    {
        setIconSize(QSize(ICON_WIDTH, ICON_HEIGHT));
        refreshIcon();
    }

protected:
    bool event(QEvent *e) override
    {
        const bool handled = QToolButton::event(e);
        if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange
            || e->type() == QEvent::DevicePixelRatioChange)
            refreshIcon();
        return handled;
    }

private:
    void refreshIcon()
    {
        setIcon(terrikon::WindowTheme::categoryIcon(m_source, iconSize(),
                                                    devicePixelRatioF(), palette()));
    }

    QIcon m_source;
};
}

SPrefsCatList::SPrefsCatList( qt_intf_t *_p_intf, QWidget *_parent ) :
                                  QWidget( _parent ), p_intf( _p_intf )
{
    auto *layout = new prefs::FlowLayout;

    /* Use autoExclusive buttons and a mapper as QButtonGroup can't
       set focus (keys) when it manages the buttons's exclusivity.
       See QT bugs 131 & 816 and QAbstractButton's source code. */
    auto *mapper = m_mapper = new QSignalMapper(layout);
    connect( mapper, &QSignalMapper::mappedInt, this, &SPrefsCatList::switchPanel );

    auto addCategory = [&]( QString label, QString ltooltip, QString icon, int numb) {
        auto *button = new CategoryButton(icon, this);
        button->setText( label );
        button->setToolTip( ltooltip );
        button->setToolButtonStyle( Qt::ToolButtonTextUnderIcon );
        button->setMinimumWidth( 40 + ICON_WIDTH );
        button->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Minimum);
        button->setAutoRaise( true );
        button->setCheckable( true );
        button->setAutoExclusive( true );
        connect( button, &QToolButton::clicked, mapper, QOverload<>::of(&QSignalMapper::map) );
        mapper->setMapping( button, numb );
        layout->addWidget( button );
    };

    addCategory( qfut(INTF_TITLE), qfut(INTF_TOOLTIP), ":/prefsmenu/spref_interface.svg" , SPrefsInterface );
    addCategory( qfut(AUDIO_TITLE), qfut(AUDIO_TOOLTIP), ":/prefsmenu/spref_audio.svg", SPrefsAudio );
    addCategory( qfut(VIDEO_TITLE), qfut(VIDEO_TOOLTIP), ":/prefsmenu/spref_video.svg", SPrefsVideo );
    addCategory( qfut(SUBPIC_TITLE), qfut(SUBPIC_TOOLTIP), ":/prefsmenu/spref_subtitles.svg", SPrefsSubtitles );
    addCategory( qfut(INPUT_TITLE), qfut(INPUT_TOOLTIP), ":/prefsmenu/spref_input.svg", SPrefsInputAndCodecs );
    addCategory( qfut(HOTKEYS_TITLE), qfut(HOTKEYS_TOOLTIP), ":/prefsmenu/spref_hotkeys.svg", SPrefsHotkeys );
    if ( vlc_ml_instance_get( p_intf ) != nullptr )
        addCategory( qfut(ML_TITLE), qfut(ML_TOOLTIP), ":/prefsmenu/spref_medialibrary.svg", SPrefsMediaLibrary );

    qobject_cast<QToolButton*>(mapper->mapping(SPrefsInterface))->setChecked(true);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing( 1 );

    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    setLayout( layout );
}

void SPrefsCatList::switchPanel(int i)
{
    if (auto *button = qobject_cast<QToolButton *>(m_mapper->mapping(i)))
    {
        button->setChecked(true);
        emit currentItemChanged(i);
    }
}

/*********************************************************************
 * The Panels
 *********************************************************************/

template<typename ControlType, typename WidgetType>
void SPrefsPanel::configGeneric(const char* option, QLabel* label, WidgetType* control)
{
    module_config_t* p_config =  config_FindConfig( option );
    if( p_config )
    {
        auto configcontrol =  new ControlType(p_config, label, control );
        controls.append( configcontrol );
    }
    else
    {
        control->setEnabled( false );
        if( label )
            label->setEnabled( false );
    }
}

template<typename ControlType, typename WidgetType>
void SPrefsPanel::configGenericNoUi(const char* option, QLabel* label, WidgetType* control)
{
    module_config_t* p_config =  config_FindConfig( option );
    if( p_config )
    {
        auto configcontrol =  new ControlType(p_config, label, control );
        controls.append( configcontrol );
    }
    else
    {
        control->setVisible( false );
        if( label )
            label->setVisible( false );
    }
}

template<typename ControlType>
void SPrefsPanel::configGenericFile(const char* option, QLabel* label, QLineEdit* control, QPushButton* button)
{
    module_config_t* p_config =  config_FindConfig( option );
    if( p_config )
    {
        auto configcontrol =  new ControlType(p_config, label, control, button );
        controls.append( configcontrol );
    }
    else
    {
        control->setEnabled( false );
        if( label )
            label->setEnabled( false );
        if( button )
            button->setEnabled( false );
    }
}

void SPrefsPanel::configBool(const char* option, QAbstractButton* control)
{
    module_config_t* p_config =  config_FindConfig( option );
    if( p_config )
    {
        auto configcontrol =  new BoolConfigControl(p_config, nullptr, control );
        controls.append( configcontrol );
    }
    else
    {
        control->setEnabled( false );
    }
}

SPrefsPanel::SPrefsPanel( qt_intf_t *_p_intf, QWidget *_parent,
                          int _number ) : QWidget( _parent ), p_intf( _p_intf )
{
    module_config_t *p_config;
    ConfigControl *control;
    number = _number;
    radioGroup = NULL;

    QVBoxLayout *panel_layout = new QVBoxLayout();
    QWidget *panel = new QWidget();
    panel_layout->setContentsMargins(3, 3, 3, 3);

    // Title Label
    QLabel *panel_label = new QLabel;
    QFont labelFont = QApplication::font();
    labelFont.setPointSize( labelFont.pointSize() + 6 );
    panel_label->setFont( labelFont );

    // Title <hr>
    QFrame *title_line = new QFrame;
    title_line->setFrameShape(QFrame::HLine);
    title_line->setFrameShadow(QFrame::Sunken);

    QFont italicFont = QApplication::font();
    italicFont.setItalic( true );

    switch( number )
    {
        /******************************
         * VIDEO Panel Implementation *
         ******************************/
        case SPrefsVideo:
        {
            auto& ui = m_videoUI;
            ui.setupUi( panel );
            panel_label->setText( qtr("Video Settings") );

            configBool( "video", ui.enableVideo );
            ui.videoZone->setEnabled( ui.enableVideo->isChecked() );
            connect( ui.enableVideo, &QCheckBox::toggled,
                     ui.videoZone, &QWidget::setEnabled );

            configBool( "fullscreen", ui.fullscreen );
            configBool( "video-deco", ui.windowDecorations );
            configGeneric<StringListConfigControl>("vout", ui.voutLabel, ui.outputModule);

            ui.fullscreenScreenBox->addItem( qtr("Automatic"), -1 );
            int i_screenCount = 0;
            foreach( QScreen* screen, QGuiApplication::screens() )
            {
                ui.fullscreenScreenBox->addItem( screen->name(), i_screenCount );
                i_screenCount++;
            }
            p_config = config_FindConfig( "qt-fullscreen-screennumber" );
            if( p_config )
            {
                int i_defaultScreen = p_config->value.i + 1;
                if ( i_defaultScreen < 0 || i_defaultScreen > ( ui.fullscreenScreenBox->count() - 1 ) )
                    ui.fullscreenScreenBox->setCurrentIndex( 0 );
                else
                    ui.fullscreenScreenBox->setCurrentIndex(p_config->value.i + 1);
            }

#ifdef _WIN32
            configBool( "directx-hw-yuv", ui.hwYUVBox );
#else
            ui.directXBox->setVisible( false );
#endif

#ifdef __OS2__
            configBool( "kva-fixt23", ui.kvaFixT23 );
            configGeneric<StringListConfigControl>( "kva-video-mode", ui.kvaVideoModeLabel,
                            ui.kvaVideoMode );
#else
            ui.kvaBox->setVisible( false );
#endif

            configGeneric<IntegerListConfigControl>( "deinterlace",  ui.deinterLabel, ui.deinterlaceBox );
            configGeneric<StringListConfigControl>( "deinterlace-mode", ui.deinterModeLabel, ui.deinterlaceModeBox );
            configGeneric<StringConfigControl>( "aspect-ratio", ui.arLabel, ui.arLine );

            configGenericFile<DirectoryConfigControl>( "snapshot-path",  ui.dirLabel,
                                 ui.snapshotsDirectory, ui.snapshotsDirectoryBrowse );
            configGeneric<StringConfigControl>( "snapshot-prefix", ui.prefixLabel, ui.snapshotsPrefix );
            configBool( "snapshot-sequential", ui.snapshotsSequentialNumbering );
            configGeneric<StringListConfigControl>( "snapshot-format", ui.formatLabel, ui.snapshotsFormat );

            break;
        }

        /******************************
         * AUDIO Panel Implementation *
         ******************************/
        case SPrefsAudio:
        {
            auto& ui = m_audioUI;
            ui.setupUi( panel );
            panel_label->setText( qtr("Audio Settings") );

            configBool( "audio", ui.enableAudio );
            ui.audioZone->setEnabled( ui.enableAudio->isChecked() );
            connect( ui.enableAudio, &QCheckBox::toggled,
                     ui.audioZone, &QWidget::setEnabled );

            /* Build if necessary */
            QGridLayout * outputAudioLayout = qobject_cast<QGridLayout *>(ui.outputAudioBox->layout());

            auto audioControl = [this, outputAudioLayout](QString key, const char* property) {
                QLabel* label = new QLabel( qtr( "Device:" ) );
                label->setMinimumSize(QSize(250, 0));
                outputAudioLayout->addWidget( label, outputAudioLayout->rowCount(), 0, 1, 1 );

                QComboBox* device = new QComboBox;
                label->setBuddy( device );
                device->setObjectName( property );
                device->setSizePolicy( QSizePolicy::Ignored, QSizePolicy::Preferred  );
                outputAudioLayout->addWidget( device, outputAudioLayout->rowCount() - 1, 1, 1, -1 );

                audioControlGroups[key] = AudioControlGroup(label, device);
                configGenericNoUi<StringListConfigControl>(property, label, device);
            };

//audioControlFile is only used for oss
#if !defined(_WIN32) && !defined( __OS2__ )
            auto audioControlFile = [this, outputAudioLayout](QString key, const char* property) {
                QLabel* label = new QLabel( qtr( "Device:" ) );
                label->setMinimumSize(QSize(250, 0));
                outputAudioLayout->addWidget( label, outputAudioLayout->rowCount(), 0, 1, 1 );

                QHBoxLayout* hboxLayout = new QHBoxLayout;
                QLineEdit* device = new QLineEdit;
                label->setBuddy( device );
                device->setObjectName( property );
                hboxLayout->addWidget( device ); \
                QPushButton * browse = new QPushButton( qtr( "Browse..." ) );
                hboxLayout->addWidget( browse );
                outputAudioLayout->addLayout( hboxLayout, outputAudioLayout->rowCount() - 1, 1, 1, 1, Qt::AlignLeft );

                audioControlGroups[key] = AudioControlGroup(label, device, browse);
                configGenericFile<FileConfigControl>(property, label, device, browse);
            };
#endif

#ifdef _WIN32
            audioControl("waveout", "waveout-audio-device" );

#elif defined( __OS2__ )
            audioControl("kai", "kai-audio-device" );
#else
            if( module_exists( "alsa" ) )
                audioControl("alsa", "alsa-audio-device" );

            if( module_exists( "oss" ) )
                audioControlFile("oss", "oss-audio-device" );
#endif

#ifdef _WIN32
            audioControl("mmdevice", "mmdevice-audio-device" );

            configGeneric<IntegerListConfigControl>( "mmdevice-passthrough",
                                                     ui.mmdevicePassthroughLabel, ui.mmdevicePassthroughBox );
#else
            ui.mmdevicePassthroughLabel->setVisible( false );
            ui.mmdevicePassthroughBox->setVisible( false );
#endif

            int i_max_volume = config_GetInt( "qt-max-volume" );

            /* Audio Options */
            ui.volumeValue->setMaximum( i_max_volume );
            ui.defaultVolume->setMaximum( i_max_volume );

            connect( ui.defaultVolume, &QSlider::valueChanged,
                     this, &SPrefsPanel::updateAudioVolume );
            connect( ui.volumeValue, QOverload<int>::of(&QSpinBox::valueChanged),
                     ui.defaultVolume, &QSlider::setValue );

            ui.defaultVolume_zone->setEnabled( ui.resetVolumeCheckbox->isChecked() );
            connect( ui.resetVolumeCheckbox, &QCheckBox::toggled,
                     ui.defaultVolume_zone, &QWidget::setEnabled );

            configGeneric<StringConfigControl>( "audio-language" , ui.langLabel, ui.preferredAudioLanguage );

            configBool( "spdif", ui.spdifBox );

            if( !module_exists( "normvol" ) )
                ui.volNormBox->setEnabled( false );
            else
            {
                configGeneric<FloatConfigControl>( "norm-max-level" , nullptr, ui.volNormSpin );
            }
            configGeneric<StringListConfigControl>( "audio-replay-gain-mode", ui.replayLabel,
                            ui.replayCombo );
            configGeneric<StringListConfigControl>( "audio-visual" , ui.visuLabel,
                            ui.visualisation);
            configBool( "audio-time-stretch", ui.autoscaleBox );

            /* Audio Output Specifics */
            configGeneric<StringListConfigControl>( "aout", ui.outputLabel, ui.outputModule );

            connect( ui.outputModule, QOverload<int>::of(&QComboBox::currentIndexChanged),
                     this, &SPrefsPanel::updateAudioOptions );

            /* File output exists on all platforms */
            configGenericFile<FileConfigControl>( "audiofile-file",  ui.fileLabel,
                                 ui.fileName, ui.fileBrowseButton );

            updateAudioOptions( ui.outputModule->currentIndex() );

            /* LastFM */
            if( module_exists( "audioscrobbler" ) )
            {
                configGeneric<StringConfigControl>( "lastfm-username", ui.lastfm_user_label,
                        ui.lastfm_user_edit );
                configGeneric<StringConfigControl>( "lastfm-password", ui.lastfm_pass_label,
                        ui.lastfm_pass_edit );

                if( config_ExistIntf( "audioscrobbler" ) )
                    ui.lastfm->setChecked( true );
                else
                    ui.lastfm->setChecked( false );

                ui.lastfm_zone->setVisible( ui.lastfm->isChecked() );

                connect( ui.lastfm, &QCheckBox::toggled, ui.lastfm_zone, &QWidget::setVisible );
            }
            else
            {
                ui.lastfm->hide();
                ui.lastfm_zone->hide();
            }

            /* Normalizer */
            connect( ui.volNormBox, &QCheckBox::toggled, ui.volNormSpin, &QDoubleSpinBox::setEnabled );

            char* psz = config_GetPsz( "audio-filter" );
            qs_filter = qfu( psz ).split( ':', Qt::SkipEmptyParts );

            free( psz );

            bool b_enabled = ( qs_filter.contains( "normvol" ) );
            ui.volNormBox->setChecked( b_enabled );
            ui.volNormSpin->setEnabled( b_enabled && ui.volNormBox->isEnabled() );

            /* Volume Label */
            updateAudioVolume( ui.defaultVolume->value() ); // First time init

            break;
        }

        /*****************************************
         * INPUT AND CODECS Panel Implementation *
         *****************************************/
        case SPrefsInputAndCodecs:
        {
            auto& ui = m_inputCodecUI;
            ui.setupUi( panel );
            panel_label->setText( qtr("Input & Codecs Settings") );

            /* Disk Devices */
            {
                ui.DVDDeviceComboBox->setToolTip(
                    qtr( "If this property is blank, different values\n"
                         "for DVD, VCD, and CDDA are set.\n"
                         "You can define a unique one or configure them \n"
                         "individually in the advanced preferences." ) );
                bool have_cdda = module_exists( "cdda" );
                char *dvd_discpath = config_GetPsz( "dvd" );
                char *vcd_discpath = config_GetPsz( "vcd" );
                char *cdda_discpath = have_cdda ? config_GetPsz( "cd-audio" ) : nullptr;
                if( dvd_discpath && vcd_discpath && ( !have_cdda || cdda_discpath ) )
                {
                    if( !strcmp( dvd_discpath, vcd_discpath ) &&
                        ( !have_cdda || !strcmp( cdda_discpath, dvd_discpath ) ) )
                    {
                        ui.DVDDeviceComboBox->setEditText( qfu( dvd_discpath ) );
                    }
                }
                free( cdda_discpath );
                free( dvd_discpath );
                free( vcd_discpath );
            }
#if !defined( _WIN32 ) && !defined( __OS2__)
            QStringList DVDDeviceComboBoxStringList = QStringList();
            DVDDeviceComboBoxStringList
                    << "dvd*" << "scd*" << "sr*" << "sg*" << "cd*";
            ui.DVDDeviceComboBox->addItems( QDir( "/dev/" )
                    .entryList( DVDDeviceComboBoxStringList, QDir::System )
                    .replaceInStrings( QRegularExpression(QStringLiteral("^")), "/dev/" )
            );
#endif
            configGeneric<StringConfigControl>( "dvd", ui.DVDLabel,
                            ui.DVDDeviceComboBox->lineEdit() );
            configGenericFile<DirectoryConfigControl>( "input-record-path",  ui.recordLabel,
                                 ui.recordPath, ui.recordBrowse );

            configGeneric<StringConfigControl>( "http-proxy", ui.httpProxyLabel, ui.proxy );
            configGeneric<IntegerConfigControl>( "postproc-q", ui.ppLabel, ui.PostProcLevel );
            configGeneric<IntegerListConfigControl>( "avi-index", ui.aviLabel, ui.AviRepair );

            /* live555 module prefs */
            configBool( "rtsp-tcp", ui.live555TransportRTSP_TCPRadio );
            if ( !module_exists( "live555" ) )
            {
                ui.live555TransportRTSP_TCPRadio->hide();
                ui.live555TransportHTTPRadio->hide();
                ui.live555TransportLabel->hide();
            }
            configGeneric<StringListConfigControl>( "dec-dev", ui.hwAccelLabel, ui.hwAccelModule );
            /* The player no longer reads this option: it chooses precise or
             * fast seeking by itself. */
            ui.fastSeekBox->hide();
            configGeneric<IntegerListConfigControl>( "avcodec-skiploopfilter", ui.filterLabel, ui.loopFilterBox );
            configGeneric<StringListConfigControl>( "sout-x264-tune", ui.x264profileLabel, ui.tuneBox );
            configGeneric<StringListConfigControl>( "sout-x264-preset", ui.x264profileLabel, ui.presetBox );
            configGeneric<StringListConfigControl>( "sout-x264-profile", ui.x264Label, ui.profileBox );
            configGeneric<StringConfigControl>( "sout-x264-level", ui.x264Label, ui.levelBox );
            configBool( "mkv-preload-local-dir", ui.mkvPreloadBox );

            /* Caching */
            /* Add the things to the ComboBox */
            ui.cachingCombo->addItem( qtr("Custom"), QVariant( CachingCustom ) );
            ui.cachingCombo->addItem( qtr("Lowest latency"), QVariant( CachingLowest ) );
            ui.cachingCombo->addItem( qtr("Low latency"), QVariant( CachingLow ) );
            ui.cachingCombo->addItem( qtr("Normal"), QVariant( CachingNormal ) );
            ui.cachingCombo->addItem( qtr("High latency"), QVariant( CachingHigh ) );
            ui.cachingCombo->addItem( qtr("Higher latency"), QVariant( CachingHigher ) );

            /* Select the accurate value of the ComboBox */
            for( int i = 1; i < ui.cachingCombo->count(); i++ )
            {
                const int policy = ui.cachingCombo->itemData( i ).toInt();
                if( std::all_of( std::begin( cachingOptions ), std::end( cachingOptions ),
                        [policy]( const char *option ) {
                            const int64_t value = config_GetInt( option );
                            return value == cachingFor( option, policy )
                                /* what these choices stored for files before */
                                || ( value == policy && policy != CachingNormal
                                     && !strcmp( option, "file-caching" ) );
                        } ) )
                    ui.cachingCombo->setCurrentIndex( i );
            }

            break;
        }

        /**********************************
         * INTERFACE Panel Implementation *
         **********************************/
        case SPrefsInterface:
        {
            auto& ui = m_interfaceUI;
            ui.setupUi( panel );
            panel_label->setText( qtr("Interface Settings") );
            prefs::reflowInterface(ui, *panel);
            const auto bind = [this](const char *option, QAbstractButton *box) { configBool(option, box); };
            if (p_intf->p_mi)
                prefs::addPlayerLook(*panel, p_intf->p_mi, m_drafts, bind,
                    [this](const char *option, QLabel *label, QComboBox *combo) {
                        configGeneric<StringListConfigControl>(option, label, combo);
                    });
            prefs::addAids(*panel, qtr("Gestures and hints"), false, bind);
            prefs::addAids(*panel, qtr("Playback and library aids"), true, bind);

            if (auto *diagnostics = terrikon::Diagnostics::instance())
            {
                auto *group = new QGroupBox(qtr("Diagnostics"), panel);
                auto *layout = new QVBoxLayout(group);
                auto *enabled = new PrefsWrapCheckBox(qtr("Keep a local diagnostics journal"), group);
                enabled->setChecked(diagnostics->journalEnabled());
                enabled->setObjectName(QStringLiteral("diagnosticsJournal"));
                m_drafts.add(enabled, [diagnostics](const QVariant &on) { diagnostics->setJournalEnabled(on.toBool()); });
                auto *help = new QLabel(qtr("The journal records player events and warning types, not typed text or media addresses. Windows hang dumps may contain parts of process memory, including private data. Windows crash dumps may also contain such data and are created independently of this setting. Nothing is sent automatically."), group);
                help->setWordWrap(true);
#ifdef _WIN32
                auto *hangs = new PrefsWrapCheckBox(qtr("Save a memory snapshot when the player hangs"), group);
                hangs->setObjectName(QStringLiteral("hangDumps"));
                hangs->setChecked(diagnostics->hangDumpsEnabled());
                m_drafts.add(hangs, [diagnostics](const QVariant &on) { diagnostics->setHangDumpsEnabled(on.toBool()); });
                // The watchdog runs with the journal.
                hangs->setEnabled(enabled->isChecked());
                connect(enabled, &QCheckBox::toggled, hangs, &QWidget::setEnabled);

                auto *crashes = new PrefsWrapCheckBox(qtr("Save a memory snapshot when the player crashes"), group);
                crashes->setObjectName(QStringLiteral("crashDumps"));
                const std::optional<bool> crashDumps = diagnostics->crashDumpsEnabled();
                crashes->setChecked(crashDumps.value_or(false));
                crashes->setEnabled(crashDumps.has_value());
                m_drafts.add(crashes, [this, diagnostics](const QVariant &on) {
                    if (!diagnostics->setCrashDumpsEnabled(on.toBool()))
                        QMessageBox::warning(this, qtr("Diagnostics"),
                            qtr("The choice about memory snapshots after a crash could not be saved. The settings folder may be read-only."));
                });
#endif
                auto *clear = new QPushButton(qtr("Delete journals and hang dumps"), group);
                auto *status = new QLabel(group);
                status->setWordWrap(true);
                layout->addWidget(enabled);
                layout->addWidget(help);
#ifdef _WIN32
                layout->addWidget(hangs);
                layout->addWidget(crashes);
                if (!crashDumps)
                {
                    auto *why = new QLabel(qtr("The choice about crashes cannot be changed: the settings folder cannot be read."), group);
                    why->setObjectName(QStringLiteral("crashDumpsProblem"));
                    why->setWordWrap(true);
                    layout->addWidget(why);
                }
#endif
                layout->addWidget(clear, 0, Qt::AlignLeft);
                layout->addWidget(status);
                connect(clear, &QPushButton::clicked, status, [diagnostics, status] {
                    status->setText(diagnostics->clearJournals()
                        ? qtr("Journals and hang dumps deleted. Crash dumps are not deleted. If recording is on, the next event starts a new journal.")
                        : qtr("Some journals or hang dumps could not be deleted. Close other Terrikon windows and try again."));
                });
                if (auto *panelLayout = qobject_cast<QBoxLayout *>(panel->layout()))
                    panelLayout->insertWidget(panelLayout->count() - 1, group);
                else if (panel->layout())
                    panel->layout()->addWidget(group);
            }

            if (MainCtx *ctx = p_intf->p_mi)
            {
                auto *group = new QGroupBox(qtr("Compatibility"), panel);
                auto *layout = new QVBoxLayout(group);
                const QString help = qtr("Automatic applies these workarounds only when needed. Turning one off does not make an unsupported driver work. Explicit startup or output options take precedence.");
                auto *intro = new QLabel(help, group);
                intro->setWordWrap(true);
                layout->addWidget(intro);
                for (size_t i = 0; i < terrikon::compatibilityRules.size(); ++i)
                {
                    const auto id = terrikon::CompatibilityId(i);
                    if (!MainCtx::compatibilitySupportedHere(id))
                        continue;
                    const auto &rule = terrikon::compatibilityRules[i];
                    auto *text = new QLabel(group);
                    auto *choice = new QComboBox(group);
                    choice->setObjectName(QLatin1String(rule.option));
                    choice->setAccessibleName(MainCtx::compatibilityName(id));
                    choice->addItem(qtr("Automatic"), 1);
                    choice->addItem(qtr("Do not apply workaround"), 0);
                    choice->setCurrentIndex(config_GetInt(rule.option) ? 0 : 1);
                    const auto updateStatus = [ctx, id, text, choice, restart = rule.restart] {
                        QString status = ctx->compatibilityActive(id)
                            ? qtr("Chosen automatically for this session.")
                            : qtr("Not applied right now.");
                        status += QLatin1Char(' ') + (restart ? qtr("Changes require restart.")
                                                             : qtr("Changes apply when video output reopens."));
                        if (!choice->currentData().toBool() &&
                            (id == terrikon::CompatibilityId::VBoxGL ||
                             id == terrikon::CompatibilityId::RegexpJit ||
                             id == terrikon::CompatibilityId::WineDump))
                            status += QLatin1Char(' ') + qtr("Override selected. This may crash the player.");
                        text->setText(MainCtx::compatibilityName(id) + QLatin1Char('\n') +
                                      MainCtx::compatibilityReason(id) + QLatin1Char('\n') + status);
                    };
                    updateStatus();
                    connect(ctx, &MainCtx::compatibilityChanged, text, updateStatus);
                    connect(choice, &QComboBox::currentIndexChanged, text, updateStatus);
                    prefs::addCompatibilityRow(*layout, *text, *choice);
                    m_compatibilityOptions.append({rule.option, choice});
                }
                if (m_compatibilityOptions.isEmpty())
                    delete group;
                else
                {
                    m_compatibilityGroup = group;
                    if (auto *panelLayout = qobject_cast<QBoxLayout *>(panel->layout()))
                        panelLayout->insertWidget(panelLayout->count() - 1, group);
                    else
                        panel->layout()->addWidget(group);
                }
            }

            /* Terrikon: the outside tools (ffmpeg, yt-dlp): what is there,
             * and the window to download, update or remove them */
            if( terrikon::Components *components = terrikon::Components::instance() )
            {
                auto *box = new QGroupBox( qtr( "Components" ), panel );
                auto *boxLayout = new QHBoxLayout( box );
                auto *status = new QLabel( box );
                status->setWordWrap( true );
                const auto describe = [components]( const char *id, const char *name ) {
                    const QString tool = QString::fromLatin1( id );
                    return components->installed( tool )
                        ? qtr( "%1: %2" ).arg( QString::fromLatin1( name ), components->version( tool ) )
                        : qtr( "%1: not installed" ).arg( QString::fromLatin1( name ) );
                };
                const auto refresh = [status, describe]() {
                    status->setText( describe( "ffmpeg", "ffmpeg" ) + QLatin1Char( '\n' )
                                     + describe( "yt-dlp", "yt-dlp" ) );
                };
                refresh();
                connect( components, &terrikon::Components::changed, status, refresh );
                auto *manage = new QPushButton( qtr( "Manage..." ), box );
                connect( manage, &QPushButton::clicked, components, &terrikon::Components::showDialog );
                boxLayout->addWidget( status, 1 );
                boxLayout->addWidget( manage, 0, Qt::AlignTop );
                if( auto *panelLayout = qobject_cast<QBoxLayout *>( panel->layout() ) )
                    panelLayout->insertWidget( panelLayout->count() - 1, box );
                else if( panel->layout() )
                    panel->layout()->addWidget( box );
            }

            /* Terrikon: a hand over what can be clicked, or the arrow */
            if( MainCtx *mainCtx = p_intf->p_mi )
                prefs::addWindowBehavior( *panel, mainCtx, m_drafts );

#ifndef _WIN32
            ui.langBox->hide();
#else
            for( size_t i = 0; i < ARRAY_SIZE( language_map ); i++)
                // Languages have their own names; only the first entry is a word.
                ui.langCombo->addItem( i ? qfu( language_map[i].name ) : qfut( language_map[i].name ),
                                       language_map[i].iso );
            WCHAR language[TERRIKON_LANGUAGE_CAPACITY];
            terrikon_load_win_language(language);
            const int selected = ui.langCombo->findData(QString::fromWCharArray(language));
            ui.langCombo->setCurrentIndex(selected < 0 ? 0 : selected);
            connect(ui.langCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                    this, [this](int value) {
                m_languageChanged = value >= 0;
            });
#endif

//            ui.defaultLabel->setFont( italicFont );
            ui.skinsLabel->setText(
                    qtr( "This is VLC's skinnable interface. You can download other skins at" )
                    + QString( " <a href=\"https://www.videolan.org/vlc/skins.php\">" )
                    + qtr( "VLC skins website" ) + QString( "</a>." ) );
            ui.skinsLabel->setFont( italicFont );

#ifdef _WIN32
            BUTTONACT( ui.assoButton, &SPrefsPanel::assoDialog );
#else
            ui.osGroupBox->hide();
#endif

            if( !module_exists( "skins2" ) )
            {
                ui.skinChoice->hide();
            }
            else
            {
                /* interface */
                char *psz_intf = config_GetPsz( "intf" );
                if( psz_intf )
                {
                    if( strstr( psz_intf, "skin" ) )
                        ui.skins->setChecked( true );
                }
                free( psz_intf );
            }

            {
                // Populate styles combobox:
                assert(qApp->property("initialStyle").isValid());
                const QString& initialStyle = qApp->property("initialStyle").toString();
                ui.stylesCombo->addItem( qtr( "System's default (%1)" ).arg( initialStyle ), initialStyle );
                const QStringList& styles = QStyleFactory::keys();
                for ( const auto& i : styles )
                {
#ifdef _WIN32
                    if( QOperatingSystemVersion::current() < QOperatingSystemVersion::Windows10 )
                    {
                        // Windows 11 style is broken on Windows < 10:
                        if( i == QLatin1String( "windows11" ) )
                            continue;
                    }
#endif
                    ui.stylesCombo->addItem( i, i );
                }
                const auto style = getSettings()->value( styleSettingsKey );

                if ( style.isValid() && style.canConvert<QString>() )
                    ui.stylesCombo->setCurrentText( style.toString() );
                ui.stylesCombo->insertSeparator( 1 );
                if ( ui.stylesCombo->currentIndex() < 0 )
                    ui.stylesCombo->setCurrentIndex( 0 ); /* default */
            }

            m_resetters.push_back( std::make_unique<PropertyResetter>( ui.stylesCombo, "currentIndex" ) );

            connect( ui.stylesCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                     this, &SPrefsPanel::changeStyle );

            radioGroup = new QButtonGroup(this);
            radioGroup->addButton( ui.modernButton, 0 );
            radioGroup->addButton( ui.classicButton, 1 );
            radioGroup->addButton( ui.skins, 2 );

            configBool( "qt-minimal-view", ui.minimalviewBox );

            /*Update layout radio buttons based on the checkState of the following checkboxes*/
            connect(ui.menuBarCheck, &QtCheckboxChanged, this, &SPrefsPanel::updateLayoutSelection);
            connect(ui.pinVideoControlsCheckbox, &QtCheckboxChanged, this, &SPrefsPanel::updateLayoutSelection);
            connect(ui.titleBarCheckBox, &QtCheckboxChanged, this, &SPrefsPanel::updateLayoutSelection);

            /*Clicking on image will check the corresponding layout radio button*/
            layoutImages = new QButtonGroup( this );
            layoutImages->addButton( ui.modernImage, 0 );
            layoutImages->addButton( ui.classicImage, 1 );
            layoutImages->addButton( ui.skinImage, 2 );

            connect( layoutImages, qOverload<QAbstractButton*>( &QButtonGroup::buttonClicked ), this, &SPrefsPanel::imageLayoutClick );

            /* Set checkboxes depending on the layout selected*/
            connect(radioGroup, &QButtonGroup::idClicked, this, &SPrefsPanel::handleLayoutChange);
            connect(layoutImages, &QButtonGroup::idClicked, this, &SPrefsPanel::handleLayoutChange);

            configBool( "embedded-video", ui.embedVideo );
            configBool( "qt-video-autoresize", ui.resizingBox );
            connect( ui.embedVideo, &QCheckBox::toggled, ui.resizingBox, &QCheckBox::setEnabled );
            ui.resizingBox->setEnabled( ui.embedVideo->isChecked() );

            configBool( "qt-system-tray", ui.systrayBox );
            configGeneric<IntegerListConfigControl>( "qt-notification", ui.notificationComboLabel,
                                                      ui.notificationCombo );
            connect( ui.systrayBox, &QCheckBox::toggled, [=]( bool checked ) {
                ui.notificationCombo->setEnabled( checked );
                ui.notificationComboLabel->setEnabled( checked );
            } );
            ui.notificationCombo->setEnabled( ui.systrayBox->isChecked() );

            configBool( "qt-pause-minimized", ui.pauseMinimizedBox );
            configBool( "play-and-pause", ui.playPauseBox );
            configGenericFile<FileConfigControl>( "skins2-last",  ui.skinFileLabel,
                                 ui.fileSkin, ui.skinBrowse );

            configBool( "metadata-network-access", ui.MetadataNetworkAccessMode );
            configBool( "qt-resolve-web-links", ui.resolveWebLinks );
            configBool( "qt-menubar", ui.menuBarCheck );


            configBool( "qt-pin-controls", ui.pinVideoControlsCheckbox );
            m_resetters.push_back(std::make_unique<PropertyResetter>(ui.pinVideoControlsCheckbox, "checked"));
            QObject::connect( ui.pinVideoControlsCheckbox, &QtCheckboxChanged, p_intf->p_mi, &MainCtx::setPinVideoControls );

            ui.colorSchemeComboBox->setModel(p_intf->p_mi->getColorScheme());
            ui.colorSchemeComboBox->setCurrentIndex(p_intf->p_mi->getColorScheme()->currentIndex());
            m_resetters.push_back(std::make_unique<PropertyResetter>(ui.colorSchemeComboBox, "currentIndex"));
            connect(ui.colorSchemeComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged),
                    p_intf->p_mi->getColorScheme(), &ColorSchemeModel::setCurrentIndex);

            setupPlayerStyles();
            configGeneric<IntegerRangeConfigControl>("qt-player-transparency",
                ui.playerTransparencyLabel, ui.playerTransparencySpin);
            configBool("qt-glass-effects", ui.playerBlurCheck);
            configBool("qt-player-reduce-transparency", ui.playerReduceTransparencyCheck);

            ui.accentColorMode->addItem(qtr("Monochrome"), QStringLiteral("mono"));
            ui.accentColorMode->addItem(qtr("Terrikon orange"), QStringLiteral("default"));
            ui.accentColorMode->addItem(qtr("System accent"), QStringLiteral("system"));
            ui.accentColorMode->addItem(qtr("Custom"), QStringLiteral("custom"));
            setAccentControls(p_intf->p_mi->accentColor());
            connect(ui.accentColorMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
                m_accentEdited = true;
                m_hasAppearanceDraft = true;
                updateAppearancePreview();
            });
            connect(ui.accentColorButton, &QPushButton::clicked, this, [this] {
                const QColor color = QColorDialog::getColor(m_customAccent, this, qtr("Choose accent color"));
                if (!color.isValid() || color == m_customAccent)
                    return;
                m_customAccent = color;
                m_accentEdited = true;
                m_hasAppearanceDraft = true;
                updateAppearancePreview();
                m_pageModel->notifyChanged(m_interfaceUI.accentColorMode);
            });

            const auto previewAppearance = [this] {
                m_hasAppearanceDraft = true;
                updateAppearancePreview();
            };
            connect(ui.playerStyleList, &QListWidget::currentItemChanged, this, previewAppearance);
            connect(ui.playerTransparencySpin, QOverload<int>::of(&QSpinBox::valueChanged),
                    this, previewAppearance);
            connect(ui.playerBlurCheck, &QCheckBox::toggled, this, previewAppearance);
            connect(ui.playerReduceTransparencyCheck, &QCheckBox::toggled, this, previewAppearance);

            const double intfScaleFloatFactor = 100;
            const auto updateIntfUserScaleFactorFromControls =
                    [this, slider = ui.intfScaleFactorSlider, spinBox = ui.intfScaleFactorSpinBox, intfScaleFloatFactor](const int value)
            {
                // Each stops at an equal value. Their signals reach the
                // preview beside the settings, so they are not blocked.
                slider->setValue( value );
                spinBox->setValue( value );
                p_intf->p_mi->setIntfUserScaleFactor( value / intfScaleFloatFactor );
            };

            ui.intfScaleFactorSlider->setRange( p_intf->p_mi->getMinIntfUserScaleFactor() * intfScaleFloatFactor
                                                 , p_intf->p_mi->getMaxIntfUserScaleFactor() * intfScaleFloatFactor);
            ui.intfScaleFactorSpinBox->setRange( p_intf->p_mi->getMinIntfUserScaleFactor() * intfScaleFloatFactor
                                                 , p_intf->p_mi->getMaxIntfUserScaleFactor() * intfScaleFloatFactor);

            updateIntfUserScaleFactorFromControls( p_intf->p_mi->getIntfUserScaleFactor() * intfScaleFloatFactor );
            m_resetters.push_back( std::make_unique<PropertyResetter>( ui.intfScaleFactorSlider, "value" ) );

            QObject::connect( ui.intfScaleFactorSlider, QOverload<int>::of(&QSlider::valueChanged)
                              , p_intf->p_mi , updateIntfUserScaleFactorFromControls );
            QObject::connect( ui.intfScaleFactorSpinBox, QOverload<int>::of(&QSpinBox::valueChanged)
                              , p_intf->p_mi , updateIntfUserScaleFactorFromControls );

            /* Terrikon: the window's transparency, under the scale */
            if (auto *grid = qobject_cast<QGridLayout *>( ui.intfScaleFactorSlider->parentWidget()->layout() ))
            {
                int row, col, rowSpan, colSpan, spinCol;
                grid->getItemPosition( grid->indexOf( ui.intfScaleFactorSlider ), &row, &col, &rowSpan, &colSpan );
                grid->getItemPosition( grid->indexOf( ui.intfScaleFactorSpinBox ), &row, &spinCol, &rowSpan, &colSpan );
                prefs::addWindowLook( *grid, col, spinCol, p_intf->p_mi, m_drafts );
            }

            DialogsProvider *provider = DialogsProvider::getInstance();

            QObject::connect( ui.toolbarEditor, &QAbstractButton::clicked, provider, &DialogsProvider::showToolbarEditorDialog);

            configBool( "qt-titlebar", ui.titleBarCheckBox );

            /* UPDATE options */
#ifdef UPDATE_CHECK
            configBool( "qt-updates-notif", ui.updatesBox );
            configGeneric<IntegerConfigControl>( "qt-updates-days", nullptr, ui.updatesDays );
            ui.updatesDays->setEnabled( ui.updatesBox->isChecked() );
            connect( ui.updatesBox, &QCheckBox::toggled,
                     ui.updatesDays, &QSpinBox::setEnabled );
#else
            ui.updatesBox->hide();
            ui.updatesDays->hide();
#endif
            /* ONE INSTANCE options */
#if !defined( _WIN32 ) && !defined(__APPLE__) && !defined(__OS2__)
            if( !module_exists( "dbus" ) )
            {
                ui.OneInterfaceMode->hide();
                ui.EnqueueOneInterfaceMode->hide();
                ui.oneInstanceFromFile->hide();
            }
            else
#endif
            {
                configBool( "one-instance", ui.OneInterfaceMode );
                configBool( "playlist-enqueue", ui.EnqueueOneInterfaceMode );
                ui.EnqueueOneInterfaceMode->setEnabled( ui.OneInterfaceMode->isChecked() );
                connect( ui.OneInterfaceMode, &QCheckBox::toggled,
                         ui.EnqueueOneInterfaceMode, &QCheckBox::setEnabled );
                configBool( "one-instance-when-started-from-file", ui.oneInstanceFromFile );
            }

            configGeneric<IntegerListConfigControl>( "qt-auto-raise", ui.autoRaiseLabel, ui.autoRaiseComboBox );

            configBool("qt-queue-folder-neighbors", ui.queueFolderNeighbors);

            /* RECENTLY PLAYED options */

            const auto hasMedialibrary = p_intf->p_mi->hasMediaLibrary();

            ui.continuePlaybackLabel->setVisible( hasMedialibrary );
            ui.continuePlaybackComboBox->setVisible( hasMedialibrary );
            ui.saveRecentlyPlayed->setVisible( hasMedialibrary );
            ui.showContinueWatching->setVisible( hasMedialibrary );
            ui.clearRecent->setVisible( hasMedialibrary );
            ui.clearRecentSpacer->changeSize( 0, 0 );

            if ( hasMedialibrary )
            {
                configGeneric<IntegerListConfigControl>( "restore-playback-pos", ui.continuePlaybackLabel, ui.continuePlaybackComboBox );
                configBool( "save-recentplay", ui.saveRecentlyPlayed );
                configBool( "qt-show-continue-watching", ui.showContinueWatching );

                ui.clearRecentSpacer->changeSize( 1, 1, QSizePolicy::Expanding, QSizePolicy::Minimum );
                MLRecentMediaModel *recentsModel = new MLRecentMediaModel( ui.clearRecent );
                recentsModel->setMl( p_intf->p_mi->getMediaLibrary() );
                connect( ui.clearRecent, &QPushButton::clicked, recentsModel, &MLRecentMediaModel::clearHistory );
            }

            break;
        }

        /**********************************
         * SUBTITLES Panel Implementation *
         **********************************/
        case SPrefsSubtitles:
        {
            auto& ui = m_subtitlesUI;
            ui.setupUi( panel );
            panel_label->setText( qtr("Subtitle & On Screen Display Settings") );

            configBool( "osd", ui.OSDBox);
            configBool( "video-title-show", ui.OSDTitleBox);
            configGeneric<IntegerListConfigControl>( "video-title-position",
                            ui.OSDTitlePosLabel, ui.OSDTitlePos );

            configBool( "spu", ui.spuActiveBox);
            ui.spuZone->setEnabled( ui.spuActiveBox->isChecked() );
            connect( ui.spuActiveBox, &QCheckBox::toggled, ui.spuZone, &QWidget::setEnabled );

            configGeneric<StringListConfigControl>( "subsdec-encoding", ui.encodLabel,
                            ui.encoding );
            configGeneric<StringConfigControl>( "sub-language", ui.subLangLabel,
                            ui.preferredLanguage );

            configGeneric<IntegerRangeConfigControl>( "sub-text-scale",
                            ui.fontSizeLabel, ui.fontSize );

            configGeneric<FontConfigControl>( "freetype-font", ui.fontLabel, ui.font );
            configGeneric<ColorConfigControl>( "freetype-color", ui.fontColorLabel, ui.fontColor );
            configGeneric<IntegerListConfigControl>( "freetype-outline-thickness",
                            ui.fontEffectLabel, ui.effect );
            configGeneric<ColorConfigControl>( "freetype-outline-color", ui.outlineColorLabel,
                            ui.outlineColor );

            configGeneric<IntegerConfigControl>( "sub-margin", ui.subsPosLabel, ui.subsPosition );

            if( module_exists( "freetype" ) )
            {
                ui.shadowCheck->setChecked( config_GetInt( "freetype-shadow-opacity" ) > 0 );
                ui.backgroundCheck->setChecked( config_GetInt( "freetype-background-opacity" ) > 0 );
            }
            else
            {
                ui.shadowCheck->setEnabled( false );
                ui.backgroundCheck->setEnabled( false );
            }

            configGeneric<IntegerListConfigControl>( "secondary-sub-alignment",
                            ui.secondarySubsAlignmentLabel, ui.secondarySubsAlignment );
            configGeneric<IntegerConfigControl>( "secondary-sub-margin", ui.secondarySubsPosLabel, ui.secondarySubsPosition );
            break;
        }

        /********************************
         * HOTKEYS Panel Implementation *
         ********************************/
        case SPrefsHotkeys:
        {
            QGridLayout *gLayout = new QGridLayout;
            panel->setLayout( gLayout );
            int line = 0;

            panel_label->setText( qtr( "Configure Hotkeys" ) );
            control = new KeySelectorControl( this );
            control->insertInto( gLayout, line );
            controls.append( control );

            line++;

            p_config = config_FindConfig( "hotkeys-y-wheel-mode" );
            control = new IntegerListConfigControl( p_config, this );
            control->insertInto( gLayout, line );
            controls.append( control );

            line++;

            p_config = config_FindConfig( "hotkeys-x-wheel-mode" );
            control = new IntegerListConfigControl( p_config, this );
            control->insertInto( gLayout, line );
            controls.append( control );

#ifdef _WIN32
            line++;

            p_config = config_FindConfig( "qt-disable-volume-keys" );
            control = new BoolConfigControl( p_config, this );
            control->insertInto( gLayout, line );
            controls.append( control );
#endif
            break;
        }

        /**************************************
         * MEDIA LIBRARY Panel Implementation *
         **************************************/
        case SPrefsMediaLibrary:
        {
            auto& ui = m_medialibUI;
            ui.setupUi( panel );
            panel_label->setText( qtr("Media Library Settings") );

            if ( vlc_ml_instance_get( p_intf ) != NULL )
            {
                AccessibleCompatAttached::setId( ui.mlGroupBox, "ml-groupbox" );
                auto foldersModel = new MLFoldersModel( this );
                foldersModel->setCtx( p_intf->p_mi );
                ui.entryPoints->setMLFoldersModel( foldersModel );
                mlFoldersEditor = ui.entryPoints;

                auto bannedFoldersModel = new MLBannedFoldersModel( this );
                bannedFoldersModel->setCtx( p_intf->p_mi );
                ui.bannedEntryPoints->setMLFoldersModel( bannedFoldersModel );
                mlBannedFoldersEditor = ui.bannedEntryPoints;

                BUTTONACT( ui.addButton, &SPrefsPanel::MLaddNewFolder );
                BUTTONACT( ui.banButton, &SPrefsPanel::MLBanFolder );

                connect( ui.reloadButton, &QPushButton::clicked
                        , p_intf->p_mi->getMediaLibrary(), &MediaLib::reload);
            }
            else
            {
                ui.mlGroupBox->hide( );
            }

            break;
        }
    }

    panel_layout->addWidget( panel_label );
    panel_layout->addWidget( title_line );

    m_scroller = new QScrollArea;
    m_scroller->setWidget(panel);
    m_scroller->setWidgetResizable(true);
    m_scroller->setFrameStyle(QFrame::NoFrame);
    setLayout(panel_layout);
    if (number != SPrefsMediaLibrary)
        setupSettingsPreview(*panel_layout);
    else
        panel_layout->addWidget(m_scroller);

    for (auto *item : std::as_const(controls))
        item->remember();
    for (const auto *widget : findChildren<QWidget *>())
        m_opened.insert(widget, prefs::controlValue(widget));

    // All pages have the same switch. A page made later takes over a change
    // that is not saved yet.
    if (auto *own = findChild<QCheckBox *>(QStringLiteral("settingsPreview")))
        for (const auto *other : window()->findChildren<QCheckBox *>(own->objectName()))
            if (other != own)
            {
                own->setChecked(other->isChecked());
                break;
            }
}

bool SPrefsPanel::edited(const QWidget *control) const
{
    return prefs::controlValue(control) != m_opened.value(control);
}

void SPrefsPanel::markSettingParts()
{
    using prefs::partOf;
    switch (number)
    {
    case SPrefsInterface:
        prefs::markParts(m_interfaceUI);
        break;
    case SPrefsAudio:
        partOf(m_audioUI.defaultVolume, m_audioUI.volumeValue);
        partOf(m_audioUI.fileBrowseButton, m_audioUI.fileName);
        for (const auto &group : std::as_const(audioControlGroups))
            if (group.button)
                partOf(group.button, group.widget);
        break;
    case SPrefsVideo:
        partOf(m_videoUI.snapshotsDirectoryBrowse, m_videoUI.snapshotsDirectory);
        break;
    case SPrefsInputAndCodecs:
        m_inputCodecUI.DVDDeviceComboBox->lineEdit()->setObjectName(QStringLiteral("DVDDevice"));
        partOf(m_inputCodecUI.DVDDeviceComboBox, m_inputCodecUI.DVDDeviceComboBox->lineEdit());
        partOf(m_inputCodecUI.recordBrowse, m_inputCodecUI.recordPath);
        partOf(m_inputCodecUI.live555TransportHTTPRadio, m_inputCodecUI.live555TransportRTSP_TCPRadio);
        break;
    default:
        break;
    }
}

// The settings on the page that a picture of another one also shows.
prefs::PictureContext SPrefsPanel::pictureContext() const
{
    prefs::PictureContext context;
    context.palette = palette();
    switch (number)
    {
    case SPrefsInterface:
    {
        const auto &ui = m_interfaceUI;
        context.style = [this](const QString &id) { return p_intf->p_mi->surfaceStyles()->catalog().find(id); };
        context.playerStyle = selectedPlayerStyle();
        context.playerTransparency = ui.playerReduceTransparencyCheck->isChecked() ? 0 : ui.playerTransparencySpin->value();
        context.playerBlur = ui.playerBlurCheck->isChecked();
        context.customAccent = m_customAccent;
        break;
    }
    case SPrefsAudio:
        context.normalizationLevel = m_audioUI.volNormSpin->value();
        break;
    case SPrefsVideo:
        context.snapshot = {m_videoUI.snapshotsDirectory->text(), m_videoUI.snapshotsPrefix->text(),
                            m_videoUI.snapshotsFormat->currentData().toString(),
                            m_videoUI.snapshotsSequentialNumbering->isChecked()};
        break;
    case SPrefsSubtitles:
    {
        const auto &ui = m_subtitlesUI;
        const auto color = [](const QWidget *button) { return QColor(QRgb(prefs::controlValue(button).toInt())); };
        auto &look = context.subtitles;
        look.text = qtr("This is a subtitle.");
        look.font = ui.font->currentFont();
        look.textScale = ui.fontSize->value();
        look.bottomMargin = prefs::subtitleMargin(ui.subsPosition->value());
        look.outlineThickness = ui.effect->currentData().toInt();
        look.foreground = color(ui.fontColor);
        look.outline = color(ui.outlineColor);
        look.shadow.setAlpha(ui.shadowCheck->isChecked() ? 128 : 0);
        look.background.setAlpha(ui.backgroundCheck->isChecked() ? 128 : 0);
        context.secondPlace = ui.secondarySubsAlignment->currentData().toInt();
        context.secondOffset = ui.secondarySubsPosition->value();
        break;
    }
    default:
        break;
    }
    return context;
}

void SPrefsPanel::setupSettingsPreview(QVBoxLayout &layout)
{
    auto *shown = new PrefsWrapCheckBox(qtr("Show a preview of each setting"), this);
    shown->setObjectName(QStringLiteral("settingsPreview"));
    configBool("qt-settings-preview", shown);
    auto *split = new prefs::SettingsSplit(m_scroller, this);
    layout.addWidget(shown);
    layout.addWidget(split, 1);

    markSettingParts();
    using Kind = prefs::SettingsPage;
    const Kind kind = number == SPrefsAudio ? Kind::Audio : number == SPrefsVideo ? Kind::Video
                    : number == SPrefsSubtitles ? Kind::Subtitles : number == SPrefsInputAndCodecs ? Kind::Input
                    : number == SPrefsHotkeys ? Kind::Hotkeys : Kind::Interface;
    auto *model = m_pageModel = new prefs::SettingsPageModel(kind, this, [](const char *option) -> QVariant {
        const module_config_t *config = config_FindConfig(option);
        if (!config)
            return {};
        switch (CONFIG_CLASS(config->i_type))
        {
        case CONFIG_ITEM_FLOAT:  return double(config->orig.f);
        case CONFIG_ITEM_STRING: return qfu(config->orig.psz);
        default:                 return qlonglong(config->orig.i);
        }
    }, this);
    const auto context = [this] { return pictureContext(); };
    const auto show = [this, split, model, context](bool on) {
        auto *dialog = qobject_cast<PrefsDialog *>(window());
        auto *pictures = dialog && on ? dialog->settingsPreviewModel() : nullptr;
        if (pictures)
            pictures->setEnabled(true);
        split->setPanel(on ? new prefs::SettingsPreviewPanel(model, pictures, context) : nullptr);
    };
    show(var_InheritBool(p_intf, "qt-settings-preview"));
    connect(shown, &QCheckBox::toggled, this, show);
    connect(shown, &QCheckBox::toggled, this, [this, shown](bool on) {
        for (auto *other : window()->findChildren<QCheckBox *>(shown->objectName()))
            other->setChecked(on);
    });
}

void SPrefsPanel::revealCompatibility()
{
    if (!m_compatibilityGroup)
        return;
    // Wait for the selected panel to be laid out before scrolling to it.
    QTimer::singleShot(0, this, [this] {
        prefs::revealGroup(*m_scroller, *m_compatibilityGroup);
    });
}


void SPrefsPanel::updateAudioOptions( int number )
{

    auto setAudioDeviceVisible = [this](QString key, bool visible) {
        const AudioControlGroup& ctrl = audioControlGroups[key];
        if (ctrl.widget)
            ctrl.widget->setVisible( visible );
        if (ctrl.label)
            ctrl.label->setVisible( visible );
        if (ctrl.button)
            ctrl.button->setVisible( visible );
    };

    QString value = m_audioUI.outputModule->itemData( number ).toString();
#ifdef _WIN32
    /* Since MMDevice is most likely to be used by default, we show MMDevice
     * options by default */
    const bool mmDeviceEnabled = value == "mmdevice" || value == "any";
    m_audioUI.mmdevicePassthroughLabel->setVisible( mmDeviceEnabled );
    m_audioUI.mmdevicePassthroughBox->setVisible( mmDeviceEnabled );
    setAudioDeviceVisible("mmdevice", mmDeviceEnabled);

    setAudioDeviceVisible("waveout", value == "waveout");
#elif defined( __OS2__ )
    setAudioDeviceVisible("kai", value == "kai");
#else
    setAudioDeviceVisible("oss", value == "oss");
    setAudioDeviceVisible("alsa", value == "alsa");

#endif
    m_audioUI.fileControl->setVisible( ( value == "afile" ) );
    m_audioUI.spdifBox->setVisible( ( value == "alsa" || value == "oss" || value == "auhal" ||
                                             value == "waveout" ) );

    int volume = getDefaultAudioVolume(qtu(value));
    bool save = true;

    if (volume >= 0)
        save = config_GetInt("volume-save");

    m_audioUI.resetVolumeCheckbox->setChecked(!save);
    m_audioUI.resetVolumeCheckbox->setEnabled(volume >= 0);

    m_audioUI.defaultVolume->setValue((volume >= 0) ? volume : 100);
    m_audioUI.defaultVolume->setEnabled(volume >= 0);
}


void SPrefsPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (number == SPrefsInterface)
        updateAppearancePreview();
}

void SPrefsPanel::hideEvent(QHideEvent *event)
{
    if (number == SPrefsInterface && p_intf->p_mi)
        p_intf->p_mi->setPlayerAppearancePreview(std::nullopt);
    QWidget::hideEvent(event);
}

QString SPrefsPanel::accentOption() const
{
    const auto mode = m_interfaceUI.accentColorMode->currentData().toString();
    return mode == QLatin1String("custom") ? m_customAccent.name() : mode;
}

void SPrefsPanel::setAccentControls(const QString &accent)
{
    auto *combo = m_interfaceUI.accentColorMode;
    const QSignalBlocker blocker(combo);
    int index = combo->findData(accent);
    if (index < 0)
    {
        const QColor color = QColor::fromString(accent);
        if (color.isValid())
            m_customAccent = color;
        index = combo->findData(QStringLiteral("custom"));
    }
    combo->setCurrentIndex(index);
}

void SPrefsPanel::updateAppearancePreview()
{
    const auto &ui = m_interfaceUI;
    const QString preset = selectedPlayerStyle();
    if (preset.isEmpty())
        return;

    ui.accentColorButton->setEnabled(ui.accentColorMode->currentData() == QStringLiteral("custom"));
    if (ui.accentColorButton->text() != m_customAccent.name().toUpper())
    {
        QPixmap swatch(16, 16);
        swatch.fill(m_customAccent);
        QPainter painter(&swatch);
        painter.setPen(ui.accentColorButton->palette().color(QPalette::Mid));
        painter.drawRect(swatch.rect().adjusted(0, 0, -1, -1));
        painter.end();
        ui.accentColorButton->setIcon(QIcon(swatch));
        ui.accentColorButton->setText(m_customAccent.name().toUpper());
    }
    updatePlayerStyleControls();
    const bool translucent = p_intf->p_mi->surfaceStyles()->catalog().effective(preset).translucent()
        && !ui.playerReduceTransparencyCheck->isChecked();
    ui.playerTransparencyLabel->setEnabled(translucent);
    ui.playerTransparencySpin->setEnabled(translucent);
    ui.playerBlurCheck->setEnabled(translucent && ui.playerTransparencySpin->value() > 0);
    if (m_hasAppearanceDraft && isVisible() && p_intf->p_mi)
        p_intf->p_mi->setPlayerAppearancePreview(MainCtx::PlayerAppearance {
            preset, ui.playerTransparencySpin->value(), ui.playerBlurCheck->isChecked(),
            ui.playerReduceTransparencyCheck->isChecked(), accentOption()
        });
}

void SPrefsPanel::setupPlayerStyles()
{
    auto &ui = m_interfaceUI;
    auto *registry = p_intf->p_mi->surfaceStyles();
    auto *list = ui.playerStyleList;
    list->setViewMode(QListView::IconMode);
    list->setMovement(QListView::Static);
    list->setResizeMode(QListView::Adjust);
    list->setWrapping(true);
    list->setUniformItemSizes(true);
    list->setWordWrap(true);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setIconSize(QSize(136, 84));
    list->setGridSize(QSize(152, 120));
    list->setSpacing(4);
    // Two rows show the built-in styles without scrolling.
    list->setMinimumHeight(2 * list->gridSize().height() + 2 * list->frameWidth() + 8);
    prefs::fitStyleCards(*list);

    connect(registry, &SurfaceStyleRegistry::changed, this, [this] {
        populatePlayerStyles(selectedPlayerStyle());
    });
    populatePlayerStyles(p_intf->p_mi->playerSurfacePreset());

    const auto select = [this](const QString &id) {
        populatePlayerStyles(id);
        m_hasAppearanceDraft = true;
        updateAppearancePreview();
    };
    const auto edit = [this, registry, select](bool editing) {
        SurfaceStyleEditor editor(registry, selectedPlayerStyle(), editing, this);
        if (editor.exec() == QDialog::Accepted)
            select(editor.savedId());
    };
    connect(ui.playerStyleDuplicate, &QPushButton::clicked, this, [edit] { edit(false); });
    connect(ui.playerStyleEdit, &QPushButton::clicked, this, [edit] { edit(true); });
    connect(ui.playerStyleList, &QListWidget::itemDoubleClicked, this, [this, registry, edit] {
        const auto *style = registry->catalog().find(selectedPlayerStyle());
        if (style && !style->builtin)
            edit(true);
    });
    connect(ui.playerStyleImport, &QPushButton::clicked, this, [this, registry, select] {
        const QString path = QFileDialog::getOpenFileName(this, qtr("Import player style"), QString(),
                                                          qtr("Player styles (*.json)"));
        if (path.isEmpty())
            return;
        QString error;
        const QString id = registry->import(path, &error);
        if (id.isEmpty())
            QMessageBox::warning(this, qtr("Import player style"),
                                 qtr("This file cannot be used as a player style:\n%1.").arg(error));
        else
            select(id);
    });
    connect(ui.playerStyleExport, &QPushButton::clicked, this, [this, registry] {
        const QString id = selectedPlayerStyle();
        const QString path = QFileDialog::getSaveFileName(this, qtr("Export player style"),
            QDir::home().filePath(id + QStringLiteral(".json")), qtr("Player styles (*.json)"));
        QString error;
        if (!path.isEmpty() && !registry->exportTo(id, path, &error))
            QMessageBox::warning(this, qtr("Export player style"),
                                 qtr("The style could not be exported:\n%1.").arg(error));
    });
    connect(ui.playerStyleDelete, &QPushButton::clicked, this, [this, registry, select] {
        const auto *style = registry->catalog().find(selectedPlayerStyle());
        if (!style || style->builtin)
            return;
        // The folder is watched: the catalog may be reloaded while the
        // question is open, so keep copies rather than the style itself
        const QString id = style->id;
        const QString name = style->name(QLocale().name());
        if (QMessageBox::question(this, qtr("Delete player style"),
                qtr("Delete the style \"%1\"? Its file is removed from the profile.").arg(name))
            != QMessageBox::Yes)
            return;
        QString error;
        if (!registry->remove(id, &error))
            QMessageBox::warning(this, qtr("Delete player style"), error);
        else
            select(SurfaceStyleCatalog::defaultId());
    });
}

void SPrefsPanel::populatePlayerStyles(const QString &selected)
{
    auto &ui = m_interfaceUI;
    const auto &catalog = p_intf->p_mi->surfaceStyles()->catalog();
    const QString locale = QLocale().name();
    const double strength = playerStyleStrength();
    const qreal dpr = devicePixelRatioF();
    const QSignalBlocker blocker(ui.playerStyleList);
    ui.playerStyleList->clear();
    ui.playerStyleList->setProperty("strength", strength);
    QListWidgetItem *current = nullptr;
    for (const SurfaceStyle &style : catalog.styles())
    {
        auto *item = new QListWidgetItem(
            QIcon(SurfaceStylePreview::render(style, ui.playerStyleList->iconSize(), dpr, strength)),
            style.name(locale), ui.playerStyleList);
        item->setData(Qt::UserRole, style.id);
        const QString description = style.document.value(QLatin1String("description")).toString();
        item->setToolTip(style.builtin
            ? (description.isEmpty() ? qtr("Built-in style") : description)
            : qtr("Your style, saved in %1").arg(style.origin));
        if (!style.builtin)
        {
            QFont font = item->font();
            font.setItalic(true);
            item->setFont(font);
        }
        if (style.id == catalog.effective(selected).id)
            current = item;
    }
    if (current)
        ui.playerStyleList->setCurrentItem(current);

    QStringList problems;
    for (const QString &error : catalog.errors())
        problems << QStringLiteral("• ") + error.toHtmlEscaped();
    ui.playerStyleStatus->setVisible(!problems.isEmpty());
    ui.playerStyleStatus->setText(problems.isEmpty() ? QString()
        : QStringLiteral("<b>%1</b><br>%2").arg(qtr("Some style files are not used:"), problems.join(QStringLiteral("<br>"))));
    updatePlayerStyleControls();
    // The signals of the list were blocked above, and the same style may
    // have been given another look.
    if (m_pageModel)
        m_pageModel->notifyChanged(ui.playerStyleList);
}

QString SPrefsPanel::selectedPlayerStyle() const
{
    const auto *item = m_interfaceUI.playerStyleList->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

double SPrefsPanel::playerStyleStrength() const
{
    const auto &ui = m_interfaceUI;
    return ui.playerReduceTransparencyCheck->isChecked() ? 0 : ui.playerTransparencySpin->value() / 100.;
}

void SPrefsPanel::updatePlayerStyleControls()
{
    auto &ui = m_interfaceUI;
    const auto *style = p_intf->p_mi->surfaceStyles()->catalog().find(selectedPlayerStyle());
    const bool own = style && !style->builtin;
    ui.playerStyleDuplicate->setEnabled(style);
    ui.playerStyleEdit->setEnabled(own);
    ui.playerStyleExport->setEnabled(style);
    ui.playerStyleDelete->setEnabled(own);

    // Thumbnails show the transparency in use, like the player does.
    const double strength = playerStyleStrength();
    if (ui.playerStyleList->property("strength").toDouble() != strength
        || !ui.playerStyleList->property("strength").isValid())
    {
        ui.playerStyleList->setProperty("strength", strength);
        const auto &catalog = p_intf->p_mi->surfaceStyles()->catalog();
        for (int i = 0; i < ui.playerStyleList->count(); ++i)
        {
            auto *item = ui.playerStyleList->item(i);
            if (const auto *s = catalog.find(item->data(Qt::UserRole).toString()))
                item->setIcon(QIcon(SurfaceStylePreview::render(*s, ui.playerStyleList->iconSize(),
                                                                devicePixelRatioF(), strength)));
        }
    }
}

void SPrefsPanel::discardLiveEdits()
{
    // A confirmed global reset replaces the old baseline. Do not write
    // the values from before opening Preferences back during destruction.
    m_resetters.clear();
}

SPrefsPanel::~SPrefsPanel()
{
    if (number == SPrefsInterface && p_intf->p_mi)
    {
        p_intf->p_mi->setPlayerAppearancePreview(std::nullopt);
        p_intf->p_mi->setWindowLookPreview(std::nullopt);
    }
    if (!m_isApplied)
        clean();

    qDeleteAll( controls ); controls.clear();
}

/* Checks the layout radio button corresponding the image clicked */
void SPrefsPanel::imageLayoutClick( QAbstractButton* btn )
{
    QAbstractButton* layoutBtn = radioGroup->buttons().at( layoutImages->id( btn ) );
    assert( layoutBtn );
    layoutBtn->setChecked( true );
}

/* Change configurations depending on the layout selected and set check states of radioGroup */
void SPrefsPanel::handleLayoutChange( int id )
{
    auto ui = m_interfaceUI;
    if (id == 0) {
        // Modern layout selected
        ui.styleStackedWidget->setCurrentIndex(0);
        ui.menuBarCheck->setChecked(false);
        ui.titleBarCheckBox->setChecked(false);
        ui.pinVideoControlsCheckbox->setChecked(false);
    }
    else if (id == 1) {
        // Classic layout selected
        ui.styleStackedWidget->setCurrentIndex(0);
        ui.menuBarCheck->setChecked(true);
        ui.titleBarCheckBox->setChecked(true);
        ui.pinVideoControlsCheckbox->setChecked(true);
    }
    else if (id == 2) {
        ui.styleStackedWidget->setCurrentIndex(1);
    }
}

void SPrefsPanel::updateLayoutSelection()
{
    auto ui = m_interfaceUI;
    bool isModern = !ui.menuBarCheck->isChecked()
                    && !ui.titleBarCheckBox->isChecked()
                    && !ui.pinVideoControlsCheckbox->isChecked();

    ui.modernButton->setChecked(isModern);

    bool isClassic = ui.menuBarCheck->isChecked()
                     && ui.titleBarCheckBox->isChecked()
                     && ui.pinVideoControlsCheckbox->isChecked();

    ui.classicButton->setChecked(isClassic);

    if (!isModern && !isClassic) {
        radioGroup->setExclusive(false);
        ui.modernButton->setChecked(false);
        ui.classicButton->setChecked(false);
        radioGroup->setExclusive(true);
    }
}

void SPrefsPanel::updateAudioVolume( int volume )
{
    m_audioUI.volumeValue->setValue( volume );
}


/* Function called from the main Preferences dialog on each SPrefs Panel */
void SPrefsPanel::apply()
{
    m_isApplied = true;

    /* Generic save for ever panel */
    QList<ConfigControl *>::const_iterator i;
    for( i = controls.cbegin() ; i != controls.cend() ; ++i )
    {
        ConfigControl *c = qobject_cast<ConfigControl *>(*i);
        c->applyChanges();
    }

    switch( number )
    {
    case SPrefsInputAndCodecs:
    {
        /* Device default selection */
        QByteArray devicepath = m_inputCodecUI.DVDDeviceComboBox->currentText().toUtf8();
        if( devicepath.size() > 0 && edited( m_inputCodecUI.DVDDeviceComboBox->lineEdit() ) )
        {
            config_PutPsz( "dvd", devicepath.constData() );
            config_PutPsz( "vcd", devicepath.constData() );
            if( module_exists( "cdda" ) )
                config_PutPsz( "cd-audio", devicepath.constData() );
        }

        /* Caching */
        QComboBox *cachingCombo = m_inputCodecUI.cachingCombo;
        int i_comboValue = cachingCombo->itemData( cachingCombo->currentIndex() ).toInt();
        if( i_comboValue && edited( cachingCombo ) )
        {
            for( const char *option : cachingOptions )
                config_PutInt( option, cachingFor( option, i_comboValue ) );
        }
        break;
    }

    /* Interfaces */
    case SPrefsInterface:
    {
        m_drafts.save();
        if (p_intf->p_mi)
            p_intf->p_mi->setWindowLookPreview(std::nullopt);
        for (const auto &[option, control] : m_compatibilityOptions)
            if (edited(control))
                config_PutInt(option, control->currentData().toInt());
        getSettings()->setValue("MainWindow/color-scheme-index", m_interfaceUI.colorSchemeComboBox->currentIndex());
        if (const QString style = selectedPlayerStyle(); !style.isEmpty() && edited(m_interfaceUI.playerStyleList))
            config_PutPsz("qt-player-surface-preset", qtu(style));
        if (m_accentEdited)
            config_PutPsz("qt-accent-color", qtu(accentOption()));
        if( edited( m_interfaceUI.skins ) )
            config_PutPsz( "intf", m_interfaceUI.skins->isChecked() ? "skins2,any" : "" );
#if !defined( _WIN32)
        if ( m_interfaceUI.stylesCombo->currentIndex() > 0 )
            getSettings()->setValue( styleSettingsKey, m_interfaceUI.stylesCombo->currentData().toString() );
        else
            getSettings()->remove( styleSettingsKey );
#endif

#ifdef _WIN32
        if (m_languageChanged && !terrikon::saveWindowsLanguage(m_interfaceUI.langCombo->currentData().toString()))
            QMessageBox::warning(this, qtr("Language"), qtr("The interface language could not be saved."));
        m_languageChanged = false;
#endif
        break;
    }

    case SPrefsVideo:
    {
        int i_fullscreenScreen =   m_videoUI.fullscreenScreenBox->currentData().toInt();
        if( edited( m_videoUI.fullscreenScreenBox ) )
            config_PutInt( "qt-fullscreen-screennumber", i_fullscreenScreen );
        break;
    }

    case SPrefsAudio:
    {
        bool b_checked = m_audioUI.volNormBox->isChecked();
        if( b_checked && !qs_filter.contains( "normvol" ) )
            qs_filter.append( "normvol" );
        if( !b_checked && qs_filter.contains( "normvol" ) )
            qs_filter.removeAll( "normvol" );

        if( edited( m_audioUI.lastfm ) )
            lastfm_Changed( m_audioUI.lastfm->checkState() );

        if( edited( m_audioUI.volNormBox ) )
            config_PutPsz( "audio-filter", qtu( qs_filter.join( ":" ) ) );

        /* Default volume. Its controls belong to the chosen output. */
        if( !edited( m_audioUI.defaultVolume ) && !edited( m_audioUI.resetVolumeCheckbox )
            && !edited( m_audioUI.outputModule ) )
            break;
        int i_volume = m_audioUI.defaultVolume->value();
        bool b_reset_volume = m_audioUI.resetVolumeCheckbox->isChecked();
        char *psz_aout = config_GetPsz( "aout" );

        float f_gain = powf( i_volume / 100.f, 3 );

#define save_vol_aout( name ) \
            module_exists( name ) && ( !psz_aout || !strcmp( psz_aout, name ) || !strcmp( psz_aout, "any" ) )

        //FIXME this is moot
#if defined( _WIN32 )
        VLC_UNUSED( f_gain );
        if( save_vol_aout( "mmdevice" ) )
            config_PutFloat( "mmdevice-volume", i_volume / 100.f );
        if( save_vol_aout( "waveout" ) )
            config_PutFloat( "waveout-volume", i_volume / 100.f );
#elif defined( Q_OS_MAC )
        VLC_UNUSED( f_gain );
        if( save_vol_aout( "auhal" ) )
            config_PutFloat( "auhal-volume", i_volume / 100.f
                    * AOUT_VOLUME_DEFAULT );
#elif defined( __OS2__ )
        if( save_vol_aout( "kai" ) )
            config_PutFloat( "kai-gain",  f_gain );
#else
        if( save_vol_aout( "alsa" ) )
            config_PutFloat( "alsa-gain", f_gain );
        if( save_vol_aout( "jack" ) )
            config_PutFloat( "jack-gain", f_gain );
#endif
#undef save_vol_aout
        free( psz_aout );

        config_PutInt( "volume-save", !b_reset_volume );

        break;
    }
    case SPrefsSubtitles:
    {
        const std::pair<QCheckBox *, const char *> boxes[] = {
            { m_subtitlesUI.shadowCheck, "freetype-shadow-opacity" },
            { m_subtitlesUI.backgroundCheck, "freetype-background-opacity" },
        };
        for( const auto &[box, option] : boxes )
        {
            if( edited( box ) && box->isChecked() != ( config_GetInt( option ) > 0 ) )
                config_PutInt( option, box->isChecked() ? 128 : 0 );
        }
        break;
    }

    case SPrefsMediaLibrary:
    {
        mlFoldersEditor->commit();
        mlBannedFoldersEditor->commit();
    }
    }
}

void SPrefsPanel::clean()
{
    for ( auto &resetter : m_resetters )
        resetter->reset();
}

void SPrefsPanel::lastfm_Changed( int i_state )
{
    if( i_state == Qt::Checked )
        config_AddIntf( "audioscrobbler" );
    else if( i_state == Qt::Unchecked )
        config_RemoveIntf( "audioscrobbler" );
}

void SPrefsPanel::changeStyle()
{
    // Empty for the default, which also follows the dark mode of the system.
    const auto *combo = m_interfaceUI.stylesCombo;
    const QString style = combo->currentIndex() > 0 ? combo->currentData().toString() : QString();

    QMetaObject::invokeMethod( qApp, [style]() {
        // Queue this call in order to prevent
        // updating the preferences dialog when
        // it is rejected:
        terrikon::WindowTheme::applyStyle( *qApp, style );
    }, Qt::QueuedConnection );
}

void SPrefsPanel::configML()
{
#ifdef SQL_MEDIA_LIBRARY
    MLConfDialog *mld = new MLConfDialog( this, p_intf );
    mld->exec();
    delete mld;
#endif
}

#ifdef _WIN32
void SPrefsPanel::assoDialog()
{
    using namespace terrikon::associations;
    const auto view = sizeof(void *) == 8 ? QSettings::Registry64Format : QSettings::Registry32Format;
    const QSettings registered(QStringLiteral("HKEY_LOCAL_MACHINE\\Software\\RegisteredApplications"), view);
    const QSettings appPath(QStringLiteral("HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\"
                                           "CurrentVersion\\App Paths\\terrikon.exe"), view);
    const QString title = qtr("File associations");
    if (!registeredCopy(registered.value(registeredName()).toString(),
                        appPath.value(QStringLiteral("Default")).toString(),
                        QCoreApplication::applicationFilePath()))
    {
        QMessageBox::information(this, title,
            qtr("This copy of Terrikon is not registered with Windows. Install Terrikon to choose it as a default app."));
        return;
    }
    const auto version = QOperatingSystemVersion::current();
    if (version >= QOperatingSystemVersion::Windows10)
    {
        // Windows 10 retired the old COM association dialog. Windows 11
        // accepts the app name; older Windows 11 builds may open the list.
        if (QDesktopServices::openUrl(defaultAppsUrl(version >= QOperatingSystemVersion::Windows11)))
            return;
    }
    else
    {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const bool uninitialize = SUCCEEDED(hr);
        if (uninitialize || hr == RPC_E_CHANGED_MODE)
        {
            {
                Microsoft::WRL::ComPtr<IApplicationAssociationRegistrationUI> ui;
                hr = CoCreateInstance(__uuidof(ApplicationAssociationRegistrationUI), nullptr,
                                      CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&ui));
                if (SUCCEEDED(hr))
                {
                    const QString name = registeredName();
                    hr = ui->LaunchAdvancedAssociationUI(reinterpret_cast<LPCWSTR>(name.utf16()));
                }
            }
            if (uninitialize)
                CoUninitialize();
            if (SUCCEEDED(hr))
                return;
        }
    }
    // Even when opening the system UI fails, never write defaults or
    // backups in HKCR here. Windows owns the user's file associations.
    QMessageBox::information(this, title,
        qtr("Windows could not open file association settings. Open Default Programs in Windows and select Terrikon."));
}

#endif /* _WIN32 */

void SPrefsPanel::MLaddNewFolder() {
    const QUrl homeDirectory = QUrl::fromLocalFile(QDir::homePath());
    QUrl newEntryPoint = QFileDialog::getExistingDirectoryUrl( this
                                                              , qtr("Please choose an entry point folder")
                                                              , homeDirectory );

    if(! newEntryPoint.isEmpty() )
        mlFoldersEditor->add( newEntryPoint );
}

void SPrefsPanel::MLBanFolder( ) {
    const QUrl homeDirectory = QUrl::fromLocalFile(QDir::homePath());
    QUrl newEntryPoint = QFileDialog::getExistingDirectoryUrl( this
                                                              , qtr("Please choose an entry point folder")
                                                              , homeDirectory );

    if(! newEntryPoint.isEmpty() )
        mlBannedFoldersEditor->add( newEntryPoint );
}
