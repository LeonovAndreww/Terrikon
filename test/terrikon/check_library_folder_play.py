#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Use real Qt directory contents and staged ML callbacks for folder playback."""

import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(os.environ["FOLDER_PLAY_REPO"]) if "FOLDER_PLAY_REPO" in os.environ else Path(__file__).resolve().parents[2]
source = (repo / "modules/gui/qt/medialibrary/medialib.cpp").read_text()
policy = (repo / "modules/gui/qt/terrikon/folder_queue_policy.hpp").read_text()
policy = policy[policy.index("inline constexpr char folderQueueOption"):policy.index("// The caller holds")]
baseline = "void MediaLib::reloadFolderQueuePreference()" not in source
a=source.index('void MediaLib::playWithFolder(')
b=source.index('void MediaLib::playFrom(',a)
body=source[a:b]
if not baseline:
 a=source.index('void MediaLib::reloadFolderQueuePreference()')
 body=source[a:b]
prefix=r'''
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QDir>
#include <QUrl>
#include <QCollator>
#include <QVector>
#include <QStringList>
#include <functional>
#include <optional>
#include <algorithm>
#include <memory>
#include <cassert>
#include <cstdio>
#include "terrikon/queue_selection.hpp"
#define EXTENSIONS_VIDEO "*.mp4;*.mkv"
namespace terrikon{
 POLICY
 struct LibraryAppend {explicit LibraryAppend(void*){}};
 struct VideoPreview{static double resumeTime(const QString&,bool){return 0.;}};
}
struct Input{QByteArray uri;const char* psz_uri;explicit Input(const QByteArray& u):uri(u),psz_uri(uri.constData()){}};
struct vlc_medialibrary_t{Input *input=nullptr;};
Input*vlc_ml_get_input_item(vlc_medialibrary_t*m,int64_t){return m->input;}
struct SharedInputItem{Input*p;SharedInputItem(Input*x,bool):p(x){};explicit operator bool()const{return p;}Input*operator->()const{return p;}Input*get()const{return p;}};
struct MLItemId{int64_t id=1;};
namespace vlc::playlist{
struct Media{
 QString url;explicit Media(Input*i):url(QString::fromUtf8(i->psz_uri)){}
 Media(const QString& u,const QString&,const QStringList&):url(u){}
 void setMediaOptions(const QStringList&){}
};
}
bool var_InheritBool(bool *value,const char*name){assert(QString::fromLatin1(name)=="qt-queue-folder-neighbors");return *value;}
bool selectedMediaExists(const QUrl&u){return u.isValid()&&!u.isEmpty()&&(!u.isLocalFile()||QFileInfo(u.toLocalFile()).isFile());}
struct Controller{
 struct Playlist{void*m_playlist=nullptr;};
 Playlist getPlaylist(){return {};}
 terrikon::PlaylistPlayIntent intent;
 QStringList queue{"existing"};QString played;
 terrikon::PlaylistPlayIntent::Token last{};
 int appends=0,replacements=0;
 void appendForSelection(const QVector<vlc::playlist::Media>& media,terrikon::PlaylistPlayIntent::Token token){
  assert(intent.accepts(token));last=token;appends++;
  for(auto&m:media)queue<<m.url;played=media.front().url;
 }
 template<class Fn>void replaceAndPlay(const QVector<vlc::playlist::Media>& media,int start,terrikon::PlaylistPlayIntent::Token token,Fn fn){
  assert(intent.accepts(token));last=token;replacements++;
  queue.clear();for(auto&m:media)queue<<m.url;played=media[start].url;
  auto selected=media[start];fn(selected);
 }
};
class MediaLib {
 public:
 bool enabled=true;bool*m_intf=&enabled;
 Controller controller;Controller*m_playlistController=&controller;
 vlc_medialibrary_t ml;
 terrikon::FolderQueuePreference m_folderQueuePreference;
 std::function<void()> completion;
 int unavailable=0,ordinaryCalls=0,scans=0;
 using Token=terrikon::PlaylistPlayIntent::Token;
 Token beginPlaybackSelection(bool replace=false){return controller.intent.begin(replace);}
 bool acceptsPlaybackSelection(Token t){return controller.intent.accepts(t);}
 void playbackSelectionUnavailable(Token t){if(acceptsPlaybackSelection(t))unavailable++;}
 void addAndPlay(const MLItemId& item){ordinaryCalls++;auto token=beginPlaybackSelection();
  if(ml.input && selectedMediaExists(QUrl(QString::fromUtf8(ml.input->psz_uri))))
   controller.appendForSelection({vlc::playlist::Media(ml.input)},token);
  else playbackSelectionUnavailable(token);
 }
 template<class Ctx,class F,class G>void runOnMLThread(MediaLib*,F f,G g){
  scans++;auto ctx=std::make_shared<Ctx>();f(&ml,*ctx);completion=[ctx,g]{g(0,*ctx);};
 }
 void finish(){if(completion){auto f=std::move(completion);f();}}
 void playWithFolder(const MLItemId&);
 void reloadFolderQueuePreference();
};
'''
if baseline:prefix+='void MediaLib::reloadFolderQueuePreference(){m_folderQueuePreference.setEnabled(enabled);}\n'
suffix=r'''
int main(int argc,char**argv){
 QCoreApplication app(argc,argv);
 QTemporaryDir tmp;assert(tmp.isValid());
 const auto dir=tmp.path();
 for(auto name:{"v1.mp4","v2.mp4","v3.mp4"}){QFile file(dir+"/"+name);assert(file.open(QIODevice::WriteOnly));}
 const auto uri=QUrl::fromLocalFile(dir+"/v2.mp4").toEncoded();Input clicked(uri);
 auto scenario=[&](int mode){
  MediaLib m;m.ml.input=&clicked;
  if(mode==0){m.enabled=false;m.reloadFolderQueuePreference();}
  m.playWithFolder({});
  const int scans=m.scans;
  if(mode==2||mode==3){m.enabled=false;m.reloadFolderQueuePreference();}
  if(mode==3){m.enabled=true;m.reloadFolderQueuePreference();}
  if(mode==4)m.beginPlaybackSelection();
  if(mode==5)m.controller.intent.queueEdited();
  m.finish();
  return std::tuple(m.controller.queue.size(),m.controller.appends,m.controller.replacements,m.ordinaryCalls,scans,m.controller.last.replacesQueue,m.controller.played);
 };
 auto check=[&](int scenarioId,int size,int append,int replace,int calls,int scans,bool repl){
  auto [sz,ap,rp,ca,sc,rr,played]=scenario(scenarioId);
  assert(sz==size&&ap==append&&rp==replace&&ca==calls&&sc==scans&&rr==repl);
  if(append||replace)assert(played==QString::fromUtf8(uri));
 };
 check(0,BASE?3:2,BASE?0:1,BASE?1:0,BASE?0:1,BASE?1:0,BASE);
 check(1,3,0,1,0,1,true);
 check(2,BASE?3:2,BASE?0:1,BASE?1:0,0,1,true);
 check(3,BASE?3:2,BASE?0:1,BASE?1:0,0,1,true);
 check(4,1,0,0,0,1,false);
 check(5,1,0,0,0,1,false);
 // Ghost selected item: only report failure, never select a sibling.
 MediaLib ghost;Input missing(QUrl::fromLocalFile(dir+"/absent.mp4").toEncoded());ghost.ml.input=&missing;
 ghost.playWithFolder({});ghost.finish();assert(ghost.unavailable==1&&ghost.controller.queue.size()==1);
 puts(BASE?"PASS baseline opt-out failure reproduced":"PASS fixed: off appends without scan, pending opt-out preserves token, new intent/edit/ghost safe");
}
'''
out=prefix.replace('POLICY',policy)+body+suffix.replace('BASE','false')

def flags(env, option):
    return shlex.split(os.environ.get(env) or subprocess.check_output(
        ["pkg-config", option, "Qt6Core"], text=True))

with TemporaryDirectory() as work:
    root = Path(work)
    (root / "folder.cpp").write_text(out)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
        "-I" + str(repo / "modules/gui/qt"), *flags("QT_CFLAGS", "--cflags"),
        str(root / "folder.cpp"), *flags("QT_LIBS", "--libs"), "-o", str(root / "check")], check=True)
    subprocess.run([str(root / "check")], check=True)
