#!/usr/bin/env python3
"""Exercise confirmed reset and Cancel with real Qt Widgets.

Extract the actual dialog functions and live-property rollback implementation;
stand in for VLC config/storage and unrelated preferences views.
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[2]
qt = repo / "modules/gui/qt"

def extract(file, prefix):
    source = (qt / file).read_text()
    begin = source.index(prefix)
    pos = source.index("{", begin)
    # The selected functions do not contain unmatched braces in strings.
    depth = 1
    end = pos + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[begin:end]

simple = "dialogs/preferences/simple_preferences.cpp"
dialog = "dialogs/preferences/preferences.cpp"
mainctx = "maininterface/mainctx.cpp"
resetter = extract(simple, "class PropertyResetter") + ";"
discard = (extract(simple, "void SPrefsPanel::discardLiveEdits()")
           if "void SPrefsPanel::discardLiveEdits()" in (qt / simple).read_text()
           else "void SPrefsPanel::discardLiveEdits() {}")
# Extract signals from the relevant block of the production loadPrefs function.
load = extract(mainctx, "void MainCtx::loadPrefs(")
signals = load[load.index("    if (callSignals)\n    {"):load.index("    loadFromVLCOption(m_hasToolbarMenu")]
program = r'''
#include <QApplication>
#include <QDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QTreeView>
#include <QAbstractItemModel>
#include <QLineEdit>
#include <QCheckBox>
#include <QLabel>
#include <QVBoxLayout>
#include <memory>
#include <optional>
#include <vector>
#include <cstdlib>
#define qtr QStringLiteral
#define vlc_assert Q_ASSERT
struct Settings { void clear() {} };
Settings *getSettings() { static Settings s; return &s; }
struct MainCtx {
    int config = 20, rendered = 20, blur = 7, renderedBlur = 7, overlay = 35, renderedOverlay = 35;
    int panel = 44, renderedPanel = 44, content = 22, renderedContent = 22;
    bool unfocused = true, renderedUnfocused = true;
    int type = 2, renderedType = 2;
    void waveformStyleChanged() {}
    void seekThumbnailsChanged() {}
    void windowTransparencyChanged() { rendered = config; }
    void windowBlurChanged() { renderedBlur = blur; renderedType = type; }
    void windowTransparentUnfocusedChanged() { renderedUnfocused = unfocused; }
    void windowContentTransparencyChanged() { renderedContent = content; }
    void overlayOpacityChanged() { renderedOverlay = overlay; }
    void panelOpacityChanged() { renderedPanel = panel; }
    void setPlayerAppearancePreview(std::nullopt_t) {}
    void reloadFromSettings() {}
    void reloadPrefs() { const bool callSignals = true;
@SIGNALS@
    }
};
struct Intf { MainCtx *p_mi; bool preferencesResetPending = false; };
MainCtx ctx;
Intf intf{&ctx};
void config_ResetAll() {
    ctx.config=55; ctx.blur=16; ctx.overlay=82; ctx.panel=100; ctx.content=0;
    ctx.unfocused=false; ctx.type=0;
}
void config_SaveConfigFile(Intf*) {}
bool journal = true, hangDumps = false;
std::optional<bool> crashDumps = false;
namespace terrikon {
namespace WindowTheme { void applyStyle(QApplication &, const QString &) {} }
bool saveWindowsLanguage(const QString &) { return true; }
struct Diagnostics {
    static Diagnostics *instance() { static Diagnostics d; return &d; }
    void setJournalEnabled(bool on) { journal = on; }
    void setHangDumpsEnabled(bool on) { hangDumps = on; }
    std::optional<bool> crashDumpsEnabled() const { return crashDumps; }
    bool setCrashDumpsEnabled(bool on) { crashDumps = on; return true; }
}; }
struct QVLCTools {
    static void saveWidgetPosition(Intf*, const char*, QWidget*) {}
};

@RESETTER@
constexpr int SPrefsInterface = 0, SPrefsMax = 3, SPrefsDefaultCat = 0;
struct SPrefsPanel : QWidget {
    QSlider slider{Qt::Horizontal, this};
    QSpinBox spin{this};
    std::vector<std::unique_ptr<PropertyResetter>> m_resetters;
    SPrefsPanel(QWidget *p) : QWidget(p) {
        slider.setRange(0,100); spin.setRange(0,100);
        slider.setValue(ctx.config); spin.setValue(ctx.config);
        connect(&slider,&QSlider::valueChanged,&spin,&QSpinBox::setValue);
        connect(&spin,&QSpinBox::valueChanged,&slider,&QSlider::setValue);
        connect(&slider,&QSlider::valueChanged,this,[](int v){ctx.config=v;ctx.windowTransparencyChanged();});
        m_resetters.push_back(std::make_unique<PropertyResetter>(&slider,"value"));
    }
    ~SPrefsPanel() {
        for(auto &resetter : m_resetters) resetter->reset();
    }
    void discardLiveEdits();
    void resetAppearanceControls() {} // pre-fix method does not touch immediate controls
};
@DISCARD@
struct ExpertTable : QTreeView {
    QAbstractItemModel *myModel() { return model(); }
};
struct PrefsDialog : QDialog {
    enum { SIMPLE, ADVANCED, EXPERT };
    Intf *p_intf=&intf;
    QStackedWidget *stack=new QStackedWidget(this), *simple_panels_stack=new QStackedWidget(this),
        *advanced_panels_stack=new QStackedWidget(this);
    SPrefsPanel *simple_panels[SPrefsMax] = {};
    struct Tree {
        PrefsDialog *dialog;
        int checked = 0; // the category button that looks pressed
        void switchPanel(int i) { checked = i; dialog->changeSimplePanel(i); }
    } tree{this}, *simple_tree=&tree;
    QTreeWidget *advanced_tree=nullptr;
    QLineEdit *tree_filter=nullptr, *expert_table_filter=nullptr;
    QCheckBox *current_filter=nullptr, *expert_table_filter_modified=nullptr;
    ExpertTable *expert_table=nullptr;
    QLabel *expert_text=new QLabel(this), *expert_longtext=new QLabel(this);
    PrefsDialog() {
        stack->addWidget(simple_panels_stack);
        stack->addWidget(advanced_panels_stack);
        stack->addWidget(new QWidget);
        setSimple();
        QVBoxLayout *layout=new QVBoxLayout(this); layout->addWidget(stack);
    }
    void changeSimplePanel(int i) {
        if (!simple_panels[i]) {
            simple_panels[i]=new SPrefsPanel(simple_panels_stack);
            simple_panels_stack->addWidget(simple_panels[i]);
        }
        simple_panels_stack->setCurrentWidget(simple_panels[i]);
    }
    void setSimple(){if(!simple_panels[SPrefsDefaultCat])changeSimplePanel(SPrefsDefaultCat);stack->setCurrentIndex(SIMPLE);}
    void setAdvanced(){stack->setCurrentIndex(ADVANCED);}
    void setExpert(){stack->setCurrentIndex(EXPERT);}
    void reset();
    void cancel();
};
@RESET@
@CANCEL@
void require(bool ok, const char *message) {
    if (!ok) { qCritical("%s", message); std::exit(1); }
}
int main(int argc,char **argv) {
    QApplication app(argc,argv);
    app.setProperty("initialStyle",app.style()->name());
    // Dismiss an ordinary dialog and ensure the old live edit rolls back.
    {
        PrefsDialog dlg;
        dlg.simple_panels[0]->slider.setValue(80);
        require(ctx.config==80,"live slide failed");
        dlg.cancel();
    }
    require(ctx.config==20,"ordinary cancel failed");
    // Reset keeps the category and the view on screen, and the page belongs to
    // the button that looks pressed, also after a look at the other views.
    for (int category = 0; category < SPrefsMax; ++category)
        for (int view = PrefsDialog::SIMPLE; view <= PrefsDialog::EXPERT; ++view)
        {
            PrefsDialog dlg;
            dlg.show();
            dlg.simple_tree->switchPanel(category);
            dlg.stack->setCurrentIndex(view);
            QTimer::singleShot(0,[] {
                auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                if (!box) std::abort();
                box->button(QMessageBox::Ok)->click();
            });
            dlg.reset();
            require(dlg.stack->currentIndex()==view,"reset left the view");
            dlg.setSimple();
            require(dlg.tree.checked==category &&
                dlg.simple_panels_stack->currentWidget()==dlg.simple_panels[category],
                "reset shows another category than the selected one");
        }
    ctx = MainCtx();
    intf.preferencesResetPending = false;
    // Click the actual Reset handler, confirm its QMessageBox, then check
    // that config, renderer and visible controls use the same new baseline.
    {
        PrefsDialog dlg;
        dlg.show();
        dlg.simple_panels[0]->slider.setValue(80);
        QTimer::singleShot(0,[] {
            auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) std::abort();
            box->button(QMessageBox::Ok)->click();
        });
        dlg.reset();
        require(ctx.config==55,"reset config failed");
        require(ctx.rendered==55,"window transparency notify missing");
        require(ctx.renderedBlur==16 && ctx.renderedType==0,"blur notify missing");
        require(ctx.renderedContent==0 && ctx.renderedOverlay==82 &&
            ctx.renderedPanel==100 && !ctx.renderedUnfocused,"other transparency notifies missing");
        require(dlg.simple_panels[0]->slider.value()==55 &&
            dlg.simple_panels[0]->spin.value()==55,"reset controls stayed stale");
        require(!journal && hangDumps,"the diagnostics are not back at their defaults");
#ifdef _WIN32
        require(crashDumps==true,"crash dumps are not back at their default");
#endif
        // A further ordinary edit and cancel must roll back to the reset baseline.
        dlg.simple_panels[0]->slider.setValue(10);
        dlg.cancel();
    }
    require(ctx.config==55 && ctx.rendered==55,"cancel restored pre-reset baseline");
    qInfo("Reset, notifications, live widgets and Cancel baseline passed");
}
'''
program = (program.replace("@RESETTER@", resetter).replace("@DISCARD@", discard)
           .replace("@SIGNALS@", signals)
           .replace("@RESET@", extract(dialog, "void PrefsDialog::reset()"))
           .replace("@CANCEL@", extract(dialog, "void PrefsDialog::cancel()")))
def flags(name, kind):
    return shlex.split(os.environ[name]) if name in os.environ else subprocess.check_output(
        ["pkg-config", kind, "Qt6Widgets"], text=True).split()

with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "reset.cpp"
    app = Path(tmp) / "reset"
    source.write_text(program)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    *flags("QT_CFLAGS", "--cflags"), str(source),
                    *flags("QT_LIBS", "--libs"), "-o", str(app)], check=True)
    subprocess.run([str(app), "-platform", "offscreen"], check=True)
