#!/usr/bin/env python3
"""Mock the Windows Shell contract. Never call a real delete or recycle service."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root / "modules/gui/qt/terrikon/media_trash.hpp").read_text()
start = source.index("enum class MediaTrashResult")
end = source.rindex("\n}\n")
body = source[start:end]
new = "class RecycleSink" in body
distinct_outcomes = "Cancelled, NotMoved" in body
model = (root / "modules/gui/qt/medialibrary/mlmediamodel.cpp").read_text()
begin = model.index("        [](quint64, Ctx &ctx) {", model.index("void MLMediaModel::moveFileToTrash"))
end = model.index("\n        });", begin)
deliver = model[begin:end] + "\n        }"
# The original QFile route is mocked too; no actual file is touched.
body = body.replace("QFile file(path)", "FakeFile file(path)").replace(
    "!QFileInfo(path).isFile()", "!true")
program = r'''
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QDir>
#include <QDebug>
#include <atomic>
#include <cstdlib>
#define _WIN32 1
#define STDMETHODCALLTYPE
using HRESULT=int;
using ULONG=unsigned long;
using DWORD=unsigned long;
using UINT=unsigned int;
using SFGAOF=DWORD;
using HWND=void*;
using LPCWSTR=const wchar_t*;
using REFIID=int;
using BOOL=int;
constexpr int S_OK=0,E_ABORT=-1,E_POINTER=-2,E_NOINTERFACE=-3,E_FAIL=-4;
constexpr HRESULT COPYENGINE_E_USER_CANCELLED=static_cast<HRESULT>(0x80270000u);
constexpr HRESULT COPYENGINE_S_USER_IGNORED=0x00270005;
constexpr DWORD ERROR_CANCELLED=1223;
constexpr HRESULT HRESULT_FROM_WIN32(DWORD code){return static_cast<HRESULT>(0x80070000u|code);}
constexpr bool SUCCEEDED(HRESULT x){return x>=0;}
constexpr bool FAILED(HRESULT x){return x<0;}
constexpr int IID_IUnknown=1,IID_IFileOperationProgressSink=2,IID_IShellItem=3,
    IID_IFileOperation=4,CLSID_FileOperation=5,CLSCTX_INPROC_SERVER=1,
    COINIT_APARTMENTTHREADED=2,COINIT_DISABLE_OLE1DDE=4,TRUE=1;
constexpr DWORD TSF_DELETE_RECYCLE_IF_POSSIBLE=0x80, SFGAO_FILESYSTEM=0x40000000,
    SFGAO_FOLDER=0x20000000, FOF_ALLOWUNDO=0x40,FOF_NOCONFIRMATION=0x10,
    FOF_WANTNUKEWARNING=0x4000,FOF_NO_CONNECTED_ELEMENTS=0x2000,
    FOFX_RECYCLEONDELETE=0x80000,INVALID_FILE_ATTRIBUTES=0xffffffff,
    ERROR_FILE_NOT_FOUND=2,ERROR_PATH_NOT_FOUND=3,ERROR_SUCCESS=0;
static struct Scenario {
    bool win8=true, flagsOk=true, ownerOk=true, preRecycle=true, newItem=true,
        gone=true, aborted=false, operationOk=true, postOk=true, directory=false;
    bool performed=false, refusedPre=false, legacy=false, postCalled=true, blockAsCancel=false;
    HRESULT performCode=S_OK, postCode=S_OK, finishCode=S_OK, abortQuery=S_OK;
    DWORD flags=0;
    HWND owner=nullptr;
    DWORD attributeError=ERROR_FILE_NOT_FOUND;
} scenario;
class QOperatingSystemVersion {
public:
    static constexpr int Windows8=8;
    static int current(){return scenario.win8?10:7;}
};
HRESULT CoInitializeEx(void*, int){return S_OK;}
void CoUninitialize(){}
struct IShellItem {
    ULONG Release(){delete this;return 0;}
    HRESULT GetAttributes(SFGAOF, SFGAOF *out){
        *out=SFGAO_FILESYSTEM|(scenario.directory?SFGAO_FOLDER:0);
        return S_OK;
    }
};
struct IFileOperationProgressSink {
    virtual HRESULT QueryInterface(REFIID,void**)=0;
    virtual ULONG AddRef()=0;
    virtual ULONG Release()=0;
    virtual HRESULT StartOperations()=0;
    virtual HRESULT FinishOperations(HRESULT)=0;
    virtual HRESULT PreRenameItem(DWORD,IShellItem*,LPCWSTR)=0;
    virtual HRESULT PostRenameItem(DWORD,IShellItem*,LPCWSTR,HRESULT,IShellItem*)=0;
    virtual HRESULT PreMoveItem(DWORD,IShellItem*,IShellItem*,LPCWSTR)=0;
    virtual HRESULT PostMoveItem(DWORD,IShellItem*,IShellItem*,LPCWSTR,HRESULT,IShellItem*)=0;
    virtual HRESULT PreCopyItem(DWORD,IShellItem*,IShellItem*,LPCWSTR)=0;
    virtual HRESULT PostCopyItem(DWORD,IShellItem*,IShellItem*,LPCWSTR,HRESULT,IShellItem*)=0;
    virtual HRESULT PreNewItem(DWORD,IShellItem*,LPCWSTR)=0;
    virtual HRESULT PostNewItem(DWORD,IShellItem*,LPCWSTR,LPCWSTR,DWORD,HRESULT,IShellItem*)=0;
    virtual HRESULT PreDeleteItem(DWORD,IShellItem*)=0;
    virtual HRESULT PostDeleteItem(DWORD,IShellItem*,HRESULT,IShellItem*)=0;
    virtual HRESULT UpdateProgress(UINT,UINT)=0;
    virtual HRESULT ResetTimer()=0;
    virtual HRESULT PauseTimer()=0;
    virtual HRESULT ResumeTimer()=0;
};
struct IFileOperation {
    IShellItem *item=nullptr;
    IFileOperationProgressSink *sink=nullptr;
    ULONG Release(){delete this;return 0;}
    HRESULT SetOperationFlags(DWORD flags){scenario.flags=flags;return scenario.flagsOk?S_OK:E_ABORT;}
    HRESULT SetOwnerWindow(HWND owner){scenario.owner=owner;return scenario.ownerOk?S_OK:E_ABORT;}
    HRESULT DeleteItem(IShellItem *source,IFileOperationProgressSink *receiver){
        item=source;sink=receiver;return S_OK;
    }
    HRESULT PerformOperations(){
        scenario.performed=true;
        DWORD flags=scenario.preRecycle?TSF_DELETE_RECYCLE_IF_POSSIBLE:0;
        if(FAILED(sink->PreDeleteItem(flags,item))) {
            scenario.refusedPre=true;
            scenario.gone=false;
            scenario.aborted=true;
            return scenario.blockAsCancel?COPYENGINE_E_USER_CANCELLED:E_ABORT;
        }
        IShellItem recycled;
        if (scenario.postCalled)
            sink->PostDeleteItem(flags,item,scenario.postOk?scenario.postCode:E_ABORT,
                                 scenario.newItem?&recycled:nullptr);
        sink->FinishOperations(scenario.finishCode);
        return scenario.operationOk?scenario.performCode:E_ABORT;
    }
    HRESULT GetAnyOperationsAborted(BOOL *out){*out=scenario.aborted;return scenario.abortQuery;}
};
HRESULT SHCreateItemFromParsingName(LPCWSTR,void*,REFIID,void **out){
    *out=new IShellItem;return S_OK;
}
HRESULT CoCreateInstance(REFIID,void*,int,REFIID,void **out){
    *out=new IFileOperation;return S_OK;
}
bool IsWindow(HWND value){return value!=nullptr;}
DWORD GetCurrentProcessId(){return 1;}
DWORD GetWindowThreadProcessId(HWND value,DWORD *pid){if(!value)return 0;*pid=value==reinterpret_cast<HWND>(123)?1:2;return 1;}
DWORD GetFileAttributesW(LPCWSTR){return scenario.gone?INVALID_FILE_ATTRIBUTES:0;}
DWORD GetLastError(){return scenario.attributeError;}
struct FakeFile {
    explicit FakeFile(const QString&){}
    bool moveToTrash(){scenario.legacy=true;return true;}
};
namespace terrikon {
@BODY@
}
void require(bool value,const char *message){
    if(!value){qCritical("%s",message);std::exit(1);}
}
using terrikon::MediaTrashResult;
struct Ctx { MediaTrashResult result; bool reloadFailed=false; };
#define qtr QStringLiteral
struct DialogErrorModel {
    QStringList messages;
    static DialogErrorModel *getInstance(){static DialogErrorModel model;return &model;}
    void pushError(const QString&,const QString &text){messages.append(text);}
};
const auto deliver = @DELIVER@;
QStringList delivered(MediaTrashResult result, bool reloadFailed=false)
{
    auto &messages=DialogErrorModel::getInstance()->messages;
    messages.clear();
    Ctx ctx{result,reloadFailed};
    deliver(0,ctx);
    return messages;
}
MediaTrashResult run(quintptr owner=123){
    // Direct mock source path, never present on an actual filesystem.
    return @CALL@;
}
int main(){
    scenario={};
    auto result=run();
    require(!scenario.legacy,"native Shell contract was bypassed by QFile");
    require(result==MediaTrashResult::Moved,"recycled item not confirmed");
    require((scenario.flags&(FOF_ALLOWUNDO|FOF_NOCONFIRMATION|FOF_WANTNUKEWARNING|FOFX_RECYCLEONDELETE))
       ==(FOF_ALLOWUNDO|FOF_NOCONFIRMATION|FOF_WANTNUKEWARNING|FOFX_RECYCLEONDELETE),"wrong Win8+ flags");
    require(scenario.owner==reinterpret_cast<HWND>(123),"parent not passed");
    scenario={};scenario.win8=false;
    require(run()==MediaTrashResult::Moved && !(scenario.flags&FOFX_RECYCLEONDELETE)
            && (scenario.flags&FOF_ALLOWUNDO),"wrong Win7 flags");
    scenario={};scenario.flagsOk=false;
    require(run()==MediaTrashResult::Failed&&!scenario.performed,"failed flags let operation run");
    scenario={};scenario.ownerOk=false;
    require(run()==MediaTrashResult::Failed&&!scenario.performed,"failed owner let operation run");
    scenario={};
    require(run(0)==MediaTrashResult::Failed&&!scenario.performed,"missing owner ran operation");
    scenario={};
    require(run(124)==MediaTrashResult::Failed&&!scenario.performed,"different owner ran operation");
    // User cancelled the native warning; PerformOperations can still return success.
    scenario={};scenario.gone=false;scenario.aborted=true;scenario.postCalled=false;
    require(run()==@CANCELLED@,"clean aborted operation reported as failure");
    require(delivered(@CANCELLED@).isEmpty(),"cancel displayed a failure dialog");
    scenario={};scenario.gone=false;scenario.newItem=false;scenario.postCode=COPYENGINE_S_USER_IGNORED;
    require(run()==@CANCELLED@,"explicit No reported as failure");
    scenario={};scenario.gone=false;scenario.newItem=false;scenario.performCode=COPYENGINE_E_USER_CANCELLED;
    require(run()==@CANCELLED@,"explicit perform cancellation reported as failure");
    scenario={};scenario.gone=false;scenario.newItem=false;scenario.postCode=HRESULT_FROM_WIN32(ERROR_CANCELLED);
    require(run()==@CANCELLED@,"explicit item cancellation reported as failure");
    scenario={};scenario.gone=false;scenario.newItem=false;scenario.finishCode=COPYENGINE_E_USER_CANCELLED;
    require(run()==@CANCELLED@,"explicit finish cancellation reported as failure");
    // A failure cannot be hidden by a generic aborted flag.
    scenario={};scenario.gone=false;scenario.newItem=false;scenario.aborted=true;scenario.performCode=E_FAIL;
    require(run()==@NOTMOVED@,"real failure treated as cancellation");
    scenario={};scenario.gone=false;scenario.newItem=false;scenario.postCode=COPYENGINE_E_USER_CANCELLED;scenario.finishCode=E_FAIL;
    require(run()==@NOTMOVED@,"non-cancellation finish error hidden");
    scenario={};scenario.gone=false;scenario.newItem=false;scenario.aborted=true;scenario.abortQuery=E_FAIL;
    require(run()==@NOTMOVED@,"failed aborted query treated as cancellation");
    scenario={};scenario.preRecycle=false;scenario.blockAsCancel=true;
    require(run()==@NOTMOVED@&&scenario.refusedPre,"safety block treated as cancellation");
    require(delivered(@NOTMOVED@).join(" ").contains("still at its original location"),"known source message missing");
    scenario={};scenario.preRecycle=false;
    require(run()==@NOTMOVED@&&scenario.refusedPre,"allowed non-recycle delete");
    scenario={};scenario.directory=true;
    require(run()==@NOTMOVED@&&scenario.refusedPre,"allowed folder delete");
    scenario={};scenario.newItem=false;
    require(run()==@UNCONFIRMED@,"no new item was described as recycled");
    scenario={};scenario.aborted=true;
    require(run()==@UNCONFIRMED@,"aborted operation described as recycled");
    scenario={};scenario.postOk=false;
    require(run()==@UNCONFIRMED@,"failed post callback described as recycled");
    scenario={};scenario.gone=false;
    require(run()==@NOTMOVED@,"source still present described as recycled");
    scenario={};scenario.attributeError=5;
    require(run()==MediaTrashResult::Failed,"access denied described as absent");
    scenario={};scenario.attributeError=5;scenario.performCode=COPYENGINE_E_USER_CANCELLED;
    require(run()==MediaTrashResult::Failed,"unknown source state treated as cancellation");
    scenario={};scenario.newItem=false;scenario.performCode=COPYENGINE_E_USER_CANCELLED;
    require(run()==@UNCONFIRMED@,"cancellation hid unconfirmed disappearance");
    require(delivered(@UNCONFIRMED@).join(" ").contains("no longer at its original location"),"unconfirmed disappearance message missing");
    qInfo("Mock Shell recycle contract passed; no real file operations");
}
'''
program = program.replace("@BODY@", body).replace("@DELIVER@", deliver)
program = program.replace("@CANCELLED@", "MediaTrashResult::Cancelled" if distinct_outcomes else "static_cast<MediaTrashResult>(4)")
program = program.replace("@NOTMOVED@", "MediaTrashResult::NotMoved" if distinct_outcomes else "static_cast<MediaTrashResult>(5)")
program = program.replace("@CALL@", 'terrikon::moveToWindowsTrash(QStringLiteral("C:/fixture.mkv"), owner)' if new else 'terrikon::moveConfirmedMediaToTrash(QStringLiteral("file:///fixture.mkv"), QStringLiteral("file:///fixture.mkv"))')
program = program.replace("@UNCONFIRMED@", "MediaTrashResult::GoneUnconfirmed" if new else "MediaTrashResult::Failed")
def flags(name, kind):
    return shlex.split(os.environ[name]) if name in os.environ else subprocess.check_output(
        ["pkg-config", kind, "Qt6Core"], text=True).split()
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "contract.cpp"
    exe = Path(tmp) / "contract"
    source.write_text(program)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    *flags("QT_CFLAGS", "--cflags"), str(source),
                    *flags("QT_LIBS", "--libs"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
