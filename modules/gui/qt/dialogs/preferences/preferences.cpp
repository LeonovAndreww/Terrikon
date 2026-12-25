/*****************************************************************************
 * preferences.cpp : Preferences
 *****************************************************************************
 * Copyright (C) 2006-2007 the VideoLAN team
 *
 * Authors: Clément Stenac <zorglub@videolan.org>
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

#include "dialogs/preferences/preferences.hpp"

#include "expert_view.hpp"
#include "preferences_geometry.hpp"
#include "preferences_layout.hpp"
#include "dialogs/preferences/complete_preferences.hpp"
#include "dialogs/preferences/simple_preferences.hpp"
#include "dialogs/dialogs/dialogmodel.hpp"
#include "dialogs/dialogs_provider.hpp"
#include "widgets/native/searchlineedit.hpp"
#include "widgets/native/qvlcframe.hpp"
#include "maininterface/mainctx.hpp"
#include "terrikon/window_theme.hpp"
#include "terrikon/diagnostics.hpp"
#include "terrikon/settings_preview.hpp"

#include <QApplication>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QRadioButton>
#include <QPushButton>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <QStackedWidget>
#include <QSplitter>
#include <QShortcut>
#include <QScreen>
#include <QPointer>
#include <QShowEvent>
#include <QTimer>
#include <QWindow>

#include <vlc_configuration.h>
#ifdef _WIN32
# include "dialogs/preferences/windows_language.hpp"
#endif
#include <vlc_modules.h>

PrefsDialog::PrefsDialog( QWindow *parent, qt_intf_t *_p_intf )
            : QVLCDialog( parent, _p_intf )
{
    setWindowTitle( qtr( "Preferences" ) );
    setWindowRole( "vlc-preferences" );
    setWindowModality( Qt::WindowModal );

    /* Whether we want it or not, we need to destroy on close to get
       consistency when reset */
    setAttribute( Qt::WA_DeleteOnClose );

    p_list = NULL;

    QGridLayout *main_layout = new QGridLayout( this );
    setLayout( main_layout );

    /* View (panel) selection */
    types = new QGroupBox( qtr("Show settings") );
    types->setAlignment( Qt::AlignHCenter );
    auto *types_l = new prefs::FlowLayout;
    types_l->setSpacing( 3 );
    types_l->setContentsMargins(3, 3, 3, 3);
    /* Terrikon: names that say what each view is */
    simple = new QRadioButton( qtr( "Main" ), types );
    simple->setToolTip( qtr( "The settings most people change, by theme" ) );
    all = new QRadioButton( qtr( "All, by module" ), types );
    all->setToolTip( qtr( "Every setting, in a tree of the player's modules" ) );
    expert = new QRadioButton( qtr( "All, as a list" ), types );
    expert->setToolTip( qtr( "Every setting in one list with a search, showing which ones were changed" ) );
    types_l->addWidget( simple );
    types_l->addWidget( all );
    types_l->addWidget( expert );
    types->setLayout( types_l );
    simple->setChecked( true );

    /* Buttons */
    QDialogButtonBox *buttonsBox = new QDialogButtonBox();
    QPushButton *save = new QPushButton( qtr( "&Save" ) );
    save->setToolTip( qtr( "Save and close the dialog" ) );
    QPushButton *cancel = new QPushButton( qtr( "&Cancel" ) );
    QPushButton *reset = new QPushButton( qtr( "&Reset Preferences" ) );

    buttonsBox->addButton( save, QDialogButtonBox::AcceptRole );
    buttonsBox->addButton( cancel, QDialogButtonBox::RejectRole );
    buttonsBox->addButton( reset, QDialogButtonBox::ResetRole );

    /* View (panel) stack */
    stack = new QStackedWidget();

    /* Simple view (panel) */
    simple_split_widget = new QWidget();
    auto *simple_layout = new QVBoxLayout( simple_split_widget );

    simple_tree_panel = new QWidget;
    simple_tree_panel->setLayout( new QVBoxLayout );
    simple_tree = NULL;
    simple_panels_stack = new QStackedWidget;
    for( int i = 0; i < SPrefsMax ; i++ )
        simple_panels[i] = NULL;

    prefs::layoutSimplePanels( *simple_layout, *simple_tree_panel, *simple_panels_stack );

    simple_tree_panel->layout()->setContentsMargins(1, 1, 1, 1);
    simple_panels_stack->setContentsMargins( 6, 0, 0, 3 );
    simple_layout->setContentsMargins(0, 0, 0, 0);

    stack->insertWidget( SIMPLE, simple_split_widget );

    /* Advanced view (panel) */
    advanced_split_widget = new QSplitter();

    advanced_tree_panel = new QWidget;
    advanced_tree_panel->setLayout( new QVBoxLayout );
    tree_filter = NULL;
    current_filter = NULL;
    advanced_tree = NULL;
    advanced_panels_stack = new QStackedWidget;

    advanced_split_widget->addWidget( advanced_tree_panel );
    advanced_split_widget->addWidget( advanced_panels_stack );

    advanced_split_widget->setSizes(QList<int>() << 300 << 550);
    advanced_tree_panel->sizePolicy().setHorizontalStretch(1);
    advanced_panels_stack->sizePolicy().setHorizontalStretch(2);

    stack->insertWidget( ADVANCED, advanced_split_widget );

    /* Expert view (panel) */
    expert_widget = new QWidget;
    expert_widget_layout = new QGridLayout;
    expert_widget->setLayout( expert_widget_layout );

    expert_table_filter = nullptr;
    expert_table = nullptr;

    expert_text = new QLabel;
    expert_longtext = new QLabel;

    expert_text->setWordWrap(true);
    expert_longtext->setWordWrap(true);

    QFont textFont = QApplication::font();
    textFont.setPointSize( textFont.pointSize() + 2 );
    textFont.setUnderline( true );
    expert_text->setFont( textFont );

    expert_widget_layout->addWidget( expert_text, 2, 0, 1, 2 );
    expert_widget_layout->addWidget( expert_longtext, 3, 0, 1, 2 );

    stack->insertWidget( EXPERT, expert_widget );

    /* Layout  */
    main_layout->addWidget( stack, 0, 0, 3, 3 );
    auto *footer = new QWidget;
    prefs::layoutFooter(*footer, *types, *buttonsBox);
    main_layout->addWidget( footer, 3, 0, 1, 3 );
    main_layout->setRowStretch( 2, 4 );
    main_layout->setContentsMargins(9, 9, 9, 9);

    switch( var_InheritInteger( p_intf, "qt-initial-prefs-view" ) )
    {
        case 2:  setExpert();   break;
        case 1:  setAdvanced(); break;
        default: setSimple();   break;
    }

    BUTTONACT( save, &PrefsDialog::save );
    BUTTONACT( cancel, &PrefsDialog::cancel );
    BUTTONACT( reset, &PrefsDialog::reset );

    BUTTONACT( simple, &PrefsDialog::setSimple );
    BUTTONACT( all, &PrefsDialog::setAdvanced );
    BUTTONACT( expert, &PrefsDialog::setExpert );

    m_defaultGeometry = QVLCTools::restoreWidgetPosition(
        p_intf, "Preferences", this, QSize(1040, 760));
}

void PrefsDialog::showEvent(QShowEvent *event)
{
    QVLCDialog::showEvent(event);
    if (event->spontaneous() || m_fitScheduled)
        return;
    m_fitScheduled = true;

    // Qt restores window coordinates in logical pixels. On first use choose
    // the player's monitor, not the primary monitor used by the generic
    // restore helper. A valid saved position stays on its own monitor.
    QScreen *target = screen();
    if (const auto *handle = windowHandle())
    {
        if (m_defaultGeometry && handle->transientParent())
            target = handle->transientParent()->screen();
        else if (!m_defaultGeometry)
        {
            if (auto *saved = QGuiApplication::screenAt(frameGeometry().center()))
                target = saved;
        }
    }

    const auto fit = [this, target = QPointer<QScreen>(target)] {
        const auto *current = target ? target.data() : screen();
        if (current)
            prefs::fitWindow(*this, current->availableGeometry(), !m_defaultGeometry);
    };
    fit();
    // Some window systems report their decoration insets only after mapping.
    // Never constrain later moves, user resizes, or changes of settings view.
    QTimer::singleShot(0, this, fit);
}

PrefsDialog::~PrefsDialog()
{
    module_list_free( p_list );
}

void PrefsDialog::setExpert()
{
    /* Lazy creation */
    if( !expert_table )
    {
        if ( !p_list )
            p_list = module_list_get( &count );

        expert_table_filter = new SearchLineEdit( expert_widget );
        expert_table_filter->setMinimumHeight( 26 );
        expert_table_filter_modified = new QCheckBox( qtr( "Modified only" ), expert_widget );

        QShortcut *search = new QShortcut( QKeySequence( QKeySequence::Find ), expert_table_filter );

        ExpertPrefsTableModel *table_model = new ExpertPrefsTableModel( p_list, count, this );
        expert_table = new ExpertPrefsTable( expert_widget );
        expert_table->setModel( table_model );
        expert_table->resizeColumnToContents( ExpertPrefsTableModel::NameField );

        expert_widget_layout->addWidget( expert_table_filter, 0, 0 );
        expert_widget_layout->addWidget( expert_table_filter_modified, 0, 1 );
        expert_widget_layout->addWidget( expert_table, 1, 0, 1, 2 );

        connect( expert_table->selectionModel(), &QItemSelectionModel::currentChanged,
                 this, &PrefsDialog::changeExpertDesc );
        connect( expert_table_filter, &SearchLineEdit::textChanged,
                 this, &PrefsDialog::expertTableFilterChanged );
        connect( expert_table_filter_modified, &QCheckBox::toggled,
                 this, &PrefsDialog::expertTableFilterModifiedToggled );
        connect( search, &QShortcut::activated,
                 expert_table_filter, QOverload<>::of(&SearchLineEdit::setFocus) );

        /* Set initial selection */
        expert_table->setCurrentIndex(
                expert_table->model()->index( 0, 0, QModelIndex() ) );
    }

    expert->setChecked( true );
    stack->setCurrentIndex( EXPERT );
    setWindowTitle( qtr( "Expert Preferences" ) );
}

void PrefsDialog::setAdvanced()
{
    /* Lazy creation */
    if( !advanced_tree )
    {
        if ( !p_list )
            p_list = module_list_get( &count );

        advanced_tree = new PrefsTree( p_intf, advanced_tree_panel, p_list, count );

        tree_filter = new SearchLineEdit( advanced_tree_panel );
        tree_filter->setMinimumHeight( 26 );

        current_filter = new QCheckBox( qtr("Only show current") );
        current_filter->setToolTip(
                    qtr("Only show modules related to current playback") );

        QShortcut *search = new QShortcut( QKeySequence( QKeySequence::Find ), tree_filter );

        advanced_tree_panel->layout()->addWidget( tree_filter );
        advanced_tree_panel->layout()->addWidget( current_filter );
        advanced_tree_panel->layout()->addWidget( advanced_tree );
        advanced_tree_panel->setSizePolicy( QSizePolicy::Maximum, QSizePolicy::Preferred );

        connect( advanced_tree, &PrefsTree::currentItemChanged, this, &PrefsDialog::changeAdvPanel );
        connect( tree_filter, &SearchLineEdit::textChanged, this, &PrefsDialog::advancedTreeFilterChanged );
        connect( current_filter, &QtCheckboxChanged, this, &PrefsDialog::onlyLoadedToggled );
        connect( search, &QShortcut::activated, tree_filter, QOverload<>::of(&SearchLineEdit::setFocus) );

        /* Set initial selection */
        advanced_tree->setCurrentIndex(
                advanced_tree->model()->index( 0, 0, QModelIndex() ) );
    }

    all->setChecked( true );
    stack->setCurrentIndex( ADVANCED );
    setWindowTitle( qtr( "Advanced Preferences" ) );
}

void PrefsDialog::setSimple()
{
    /* If no simple_tree, create one, connect it */
    if( !simple_tree )
    {
        simple_tree = new SPrefsCatList( p_intf, simple_tree_panel );
        connect( simple_tree, &SPrefsCatList::currentItemChanged,
                 this, &PrefsDialog::changeSimplePanel );
        simple_tree_panel->layout()->addWidget( simple_tree );
        simple_tree_panel->setSizePolicy( QSizePolicy::Preferred, QSizePolicy::Preferred );
    }

    if( ! simple_panels[SPrefsDefaultCat] )
        changeSimplePanel( SPrefsDefaultCat );

    simple->setChecked( true );
    stack->setCurrentIndex( SIMPLE );
    setWindowTitle( qtr( "Simple Preferences" ) );
}

terrikon::SettingsPreviewModel *PrefsDialog::settingsPreviewModel()
{
    if (!m_settingsPreview)
        m_settingsPreview = new terrikon::SettingsPreviewModel(
            VLC_OBJECT(p_intf), var_InheritBool(p_intf, "qt-settings-preview"), this);
    return m_settingsPreview;
}

void PrefsDialog::showCompatibility()
{
    setSimple();
    simple_tree->switchPanel(SPrefsInterface);
    simple_panels[SPrefsInterface]->revealCompatibility();
}

/* Switching from on simple panel to another */
void PrefsDialog::changeSimplePanel( int number )
{
    if( ! simple_panels[number] )
    {
        SPrefsPanel *insert = new SPrefsPanel( p_intf, simple_panels_stack, number ) ;
        simple_panels_stack->insertWidget( number, insert );
        simple_panels[number] = insert;
    }
    simple_panels_stack->setCurrentWidget( simple_panels[number] );
}

/* Changing from one Advanced Panel to another */
void PrefsDialog::changeAdvPanel( QTreeWidgetItem *item )
{
    if( item == NULL ) return;
    PrefsTreeItem *node = static_cast<PrefsTreeItem *>( item );

    if( !node->panel )
    {
        node->panel = new AdvPrefsPanel( p_intf, advanced_panels_stack, node );
        advanced_panels_stack->addWidget( node->panel );
    }
    advanced_panels_stack->setCurrentWidget( node->panel );
}

/* Changing from one Expert item description to another */
void PrefsDialog::changeExpertDesc( const QModelIndex &current, const QModelIndex &previous )
{
    Q_UNUSED( previous );
    if( !current.isValid() )
       return;
    ExpertPrefsTableItem *item = expert_table->myModel()->itemAt( current );

    expert_text->setText( item->getTitle() );
    expert_longtext->setText( item->getDescription() );
}

/* Actual apply and save for the preferences */
void PrefsDialog::save()
{
    // Every view that was opened may hold edits, and writes only those. The
    // one on screen comes last: it wins where two views changed one option.
    const auto apply = [this]( int view ) {
        if( view == SIMPLE )
        {
            for( auto *panel : simple_panels )
                if( panel )
                    panel->apply();
        }
        else if( view == ADVANCED && advanced_tree )
            advanced_tree->applyAll();
        else if( view == EXPERT && expert_table )
            expert_table->applyAll();
    };
    const int shown = stack->currentIndex();
    for( int view : { SIMPLE, ADVANCED, EXPERT } )
        if( view != shown )
            apply( view );
    apply( shown );

    /* Save to file */
    if( config_SaveConfigFile( p_intf ) != 0 )
    {
        DialogErrorModel::getInstance()->pushError(
            qtr( "Cannot save Configuration" ),
            qtr("Preferences file could not be saved")
        );
        if (p_intf->b_isDialogProvider)
        {
            //at this point we are closing the preference dialog which is modal,
            //we need to postpone the dialog raising up
            QMetaObject::invokeMethod(DialogsProvider::getInstance(), [](){
                DialogsProvider::getInstance()->messagesDialog(1);
            }, Qt::QueuedConnection);
        }
    }

    if( p_intf->p_mi )
        p_intf->p_mi->reloadPrefs();
    accept();

    // Don't save widget position if reset is pending
    if( !p_intf->preferencesResetPending )
        QVLCTools::saveWidgetPosition( p_intf, "Preferences", this );

    if( p_intf->preferencesResetPending )
    {
        int restart = QMessageBox::question(
                          this,
                          qtr( "Restart Required" ),
                          qtr( "Terrikon needs to be restarted for the reset to take full effect.\n\nRestart now?" ),
                          QMessageBox::Yes | QMessageBox::No,
                          QMessageBox::Yes);
        
        if( restart == QMessageBox::Yes )
        {
            // Quit VLC
            emit p_intf->p_mi->askToQuit();
        }
        else
        {
            // User chose not to restart - clear the flag
            p_intf->preferencesResetPending = false;
        }
    }

}

/* Clean the preferences, dunno if it does something really */
void PrefsDialog::cancel()
{
    bool wasResetting = p_intf->preferencesResetPending;
    
    // Clear the reset flag
    p_intf->preferencesResetPending = false;
    
    if( !wasResetting )
        QVLCTools::saveWidgetPosition( p_intf, "Preferences", this );
    reject();
}

/* Reset all the preferences, when you click the button */
void PrefsDialog::reset()
{
    int ret = QMessageBox::question(
                 this,
                 qtr( "Reset Preferences" ),
                 qtr( "Are you sure you want to reset your Terrikon preferences?" ),
                 QMessageBox::Ok | QMessageBox::Cancel,
                 QMessageBox::Ok);

    if( ret == QMessageBox::Ok )
    {
        // Discard the controls before resetting the configuration. Their
        // drafts (including live slider previews) no longer apply, and
        // Cancel must never restore the pre-reset values.
        const int view = stack->currentIndex();
        int category = SPrefsDefaultCat;
        for (int i = 0; i < SPrefsMax; ++i)
        {
            if (simple_panels[i] && simple_panels_stack->currentWidget() == simple_panels[i])
                category = i;
        }
        for (auto *&panel : simple_panels)
        {
            if (!panel)
                continue;
            panel->discardLiveEdits();
            simple_panels_stack->removeWidget(panel);
            delete panel;
            panel = nullptr;
        }

        // The other views also keep drafts of config values. Recreate
        // them lazily from the reset config instead of saving stale edits.
        if (advanced_tree)
        {
            disconnect(advanced_tree, nullptr, this, nullptr);
            delete advanced_tree;
            advanced_tree = nullptr;
            delete tree_filter;
            tree_filter = nullptr;
            delete current_filter;
            current_filter = nullptr;
            while (auto *panel = advanced_panels_stack->widget(0))
            {
                advanced_panels_stack->removeWidget(panel);
                delete panel;
            }
        }
        if (expert_table)
        {
            auto *model = expert_table->myModel();
            delete expert_table;
            expert_table = nullptr;
            delete model;
            delete expert_table_filter;
            expert_table_filter = nullptr;
            delete expert_table_filter_modified;
            expert_table_filter_modified = nullptr;
            expert_text->clear();
            expert_longtext->clear();
        }

        config_ResetAll();
        config_SaveConfigFile( p_intf );
        getSettings()->clear();
        // The journal keeps its own state next to the setting.
        if (auto *diagnostics = terrikon::Diagnostics::instance())
        {
            diagnostics->setJournalEnabled(false);
            diagnostics->setHangDumpsEnabled(true);
#ifdef _WIN32
            if (diagnostics->crashDumpsEnabled() == std::optional(false) && !diagnostics->setCrashDumpsEnabled(true))
                QMessageBox::warning(this, qtr("Diagnostics"),
                    qtr("The choice about memory snapshots after a crash could not be saved. The settings folder may be read-only."));
#endif
        }
        p_intf->preferencesResetPending = true;
        if (p_intf->p_mi)
        {
            p_intf->p_mi->setPlayerAppearancePreview(std::nullopt);
            p_intf->p_mi->reloadPrefs();
            p_intf->p_mi->reloadFromSettings();
        }

#ifdef _WIN32
        if (!terrikon::saveWindowsLanguage(QStringLiteral("auto")))
            QMessageBox::warning(this, qtr("Language"), qtr("The interface language could not be saved."));
#endif
        // As with the normal style control, defer the style change until the
        // dialog has finished handling the click.
        QMetaObject::invokeMethod(qApp, [] {
            terrikon::WindowTheme::applyStyle(*qApp, QString());
        }, Qt::QueuedConnection);

        // Recreate the same visible category from the new baseline, so
        // subsequent edits still have ordinary Cancel semantics.
        if (simple_tree)
        {
            // This rebuilds the default category and shows it, so it has to
            // come before the return to the category on screen.
            setSimple();
            simple_tree->switchPanel(category);
        }
        if (view == ADVANCED)
            setAdvanced();
        else if (view == EXPERT)
            setExpert();
        else
            setSimple();
    }
}

void PrefsDialog::expertTableFilterModifiedToggled( bool checked )
{
    expert_table->filter( expert_table_filter->text(), checked );
}

void PrefsDialog::expertTableFilterChanged( const QString & text )
{
    expert_table->filter( text, expert_table_filter_modified->isChecked() );
}

void PrefsDialog::advancedTreeFilterChanged( const QString & text )
{
    advanced_tree->filter( text );
}

void PrefsDialog::onlyLoadedToggled()
{
    advanced_tree->setLoadedOnly( current_filter->isChecked() );
}
