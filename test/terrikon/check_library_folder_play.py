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
 static QString resumeKey;
 static int resumeCalls=0;
 struct VideoPreview{static double resumeTime(const QString&key,bool take){assert(take);resumeKey=key;++resumeCalls;return 12.34;}};
}
struct Input{QByteArray uri;const char* psz_uri;explicit Input(const QByteArray& u):uri(u),psz_uri(uri.constData()){}};
struct vlc_medialibrary_t{Input *input=nullptr;};
Input*vlc_ml_get_input_item(vlc_medialibrary_t*m,int64_t){return m->input;}
struct SharedInputItem{Input*p;SharedInputItem(Input*x,bool):p(x){};explicit operator bool()const{return p;}Input*operator->()const{return p;}Input*get()const{return p;}};
struct MLItemId{int64_t id=1;};
namespace vlc::playlist{
struct Media{
 QString url;QStringList options;explicit Media(Input*i):url(QString::fromUtf8(i->psz_uri)){}
 Media(const QString& u,const QString&,const QStringList&):url(u){}
 void setMediaOptions(const QStringList&v){options=v;}
};
}
bool var_InheritBool(bool *value,const char*name){assert(QString::fromLatin1(name)=="qt-queue-folder-neighbors");return *value;}
bool selectedMediaExists(const QUrl&u){return u.isValid()&&!u.isEmpty()&&(!u.isLocalFile()||QFileInfo(u.toLocalFile()).isFile());}
struct Controller{
 struct Playlist{void*m_playlist=nullptr;};
 Playlist getPlaylist(){return {};}
 terrikon::PlaylistPlayIntent intent;
 QStringList queue{"existing"};QString played;QStringList playOptions;
 terrikon::PlaylistPlayIntent::Token last{};
 int appends=0,replacements=0;
 using Prepare=std::function<void(vlc::playlist::Media&)>;
 void appendForSelection(const QVector<vlc::playlist::Media>& media,terrikon::PlaylistPlayIntent::Token token,Prepare prepare={}){
  assert(intent.acceptsAppend(token));last=token;appends++;
  auto staged=media;
  if(intent.accepts(token)){
   if(prepare)prepare(staged.front());
   played=staged.front().url;playOptions=staged.front().options;
  }
  for(auto&m:staged)queue<<m.url;
 }
 template<class Fn>void replaceAndPlay(const QVector<vlc::playlist::Media>& media,int start,terrikon::PlaylistPlayIntent::Token token,Fn fn){
  assert(intent.accepts(token));last=token;replacements++;
  queue.clear();for(auto&m:media)queue<<m.url;played=media[start].url;
  auto selected=media[start];fn(selected);playOptions=selected.options;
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
 bool acceptsPlaybackAppend(Token t){return controller.intent.acceptsAppend(t);}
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
  terrikon::resumeCalls=0;terrikon::resumeKey.clear();
  if(mode==0||mode==6||mode==7){m.enabled=false;m.reloadFolderQueuePreference();}
  m.playWithFolder({});
  const int lookups=m.scans;
  if(mode==2||mode==3){m.enabled=false;m.reloadFolderQueuePreference();}
  if(mode==3){m.enabled=true;m.reloadFolderQueuePreference();}
  if(mode==4||mode==6)m.beginPlaybackSelection();
  if(mode==5){m.controller.queue<<"enqueued";m.controller.intent.queueEdited();}
  if(mode==7||mode==8){m.controller.queue.clear();m.controller.intent.queueCleared();}
  m.finish();
  if(mode==5)assert((m.controller.queue==QStringList{"existing","enqueued",QString::fromUtf8(uri)}));
  return std::tuple(m.controller.queue.size(),m.controller.appends,m.controller.replacements,m.ordinaryCalls,lookups,m.controller.last.replacesQueue,m.controller.played,m.controller.playOptions,terrikon::resumeCalls,terrikon::resumeKey);
 };
 auto check=[&](int scenarioId,int size,int append,int replace,int lookups,bool repl,bool play){
  auto [sz,ap,rp,ca,sc,rr,played,options,resumed,key]=scenario(scenarioId);
  if(play){
   assert(played==QString::fromUtf8(uri)&&options==QStringList{":start-time=12.34"});
   assert(resumed==1&&key==QUrl::fromPercentEncoding(uri));
  } else assert(played.isEmpty()&&resumed==0);
  assert(sz==size&&ap==append&&rp==replace&&ca==0&&sc==lookups&&rr==repl);
 };
 check(5,3,1,0,1,false,true);
 check(0,2,1,0,1,false,true);
 check(1,3,0,1,1,true,true);
 check(2,2,1,0,1,false,true);
 check(3,2,1,0,1,false,true);
 check(4,1,0,0,1,false,false);
 check(6,2,1,0,1,false,false);
 check(7,0,0,0,1,false,false);
 check(8,0,0,0,1,false,false);
 // A real later selection remains playing, even if the folder result
 // arrives afterwards.
 MediaLib newer;newer.ml.input=&clicked;terrikon::resumeCalls=0;
 newer.playWithFolder({});
 const auto next=newer.beginPlaybackSelection();
 newer.controller.appendForSelection({vlc::playlist::Media("later.mp4",{}, {})},next);
 newer.finish();
 assert(newer.controller.played=="later.mp4"&&newer.controller.queue.size()==2&&terrikon::resumeCalls==0);
 // A queue edit followed by a missing selected file still reports the
 // current explicit intent's failure rather than silently choosing a sibling.
 MediaLib editedGhost;Input absent(QUrl::fromLocalFile(dir+"/absent.mp4").toEncoded());
 editedGhost.ml.input=&absent;editedGhost.playWithFolder({});
 editedGhost.controller.intent.queueEdited();editedGhost.finish();
 assert(editedGhost.unavailable==1&&editedGhost.controller.queue.size()==1);
 // Ghost selected item: only report failure, never select a sibling.
 MediaLib ghost;Input missing(QUrl::fromLocalFile(dir+"/absent.mp4").toEncoded());ghost.ml.input=&missing;
 ghost.playWithFolder({});ghost.finish();assert(ghost.unavailable==1&&ghost.controller.queue.size()==1);
 puts("PASS: selected preview resume, off appends, pending opt-out, later intent/edit/ghost safe");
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
