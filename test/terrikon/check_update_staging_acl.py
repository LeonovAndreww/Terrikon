#!/usr/bin/env python3
"""Exercise the staging ACL contract with a mock Win32 API; no system ACL changes."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

root = Path(__file__).resolve().parents[2]
source = (root / "modules/gui/qt/dialogs/help/help.cpp").read_text()
start = source.index("class UpdateStaging")
impl = source[start:source.index("\n};", start) + 3]
if "class UpdateDirectorySecurity" in source:
    start = source.index("class UpdateDirectorySecurity")
    impl = source[start:source.index("\n};", start) + 3] + "\n" + impl

code = r'''
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <algorithm>
#include <vector>
#include <cstdint>
#include <cstdlib>
#include <QDebug>
#define _WIN32 1
using DWORD=uint32_t;
using BYTE=uint8_t;
using BOOL=int;
using HANDLE=void*;
using PSID=void*;
using LPCWSTR=const wchar_t*;
using SECURITY_DESCRIPTOR_CONTROL=unsigned short;
constexpr BOOL TRUE=1,FALSE=0;
constexpr DWORD ERROR_SUCCESS=0, ERROR_ALREADY_EXISTS=183, TOKEN_QUERY=8, TokenUser=1,
    WinLocalSystemSid=22, WinBuiltinAdministratorsSid=26, SECURITY_MAX_SID_SIZE=68,
    ACL_REVISION=2, SECURITY_DESCRIPTOR_REVISION=1, FILE_ALL_ACCESS=0x1f01ff,
    OBJECT_INHERIT_ACE=1, CONTAINER_INHERIT_ACE=2, ACCESS_ALLOWED_ACE_TYPE=0,
    SE_DACL_PROTECTED=0x1000, OWNER_SECURITY_INFORMATION=1,DACL_SECURITY_INFORMATION=4,
    SE_FILE_OBJECT=1,READ_CONTROL=0x20000,FILE_READ_ATTRIBUTES=0x80,DELETE=0x10000,
    FILE_SHARE_READ=1,FILE_SHARE_WRITE=2,OPEN_EXISTING=3,
    FILE_FLAG_BACKUP_SEMANTICS=0x02000000,FILE_FLAG_OPEN_REPARSE_POINT=0x00200000,
    FILE_ATTRIBUTE_DIRECTORY=0x10,FILE_ATTRIBUTE_REPARSE_POINT=0x400,FileDispositionInfo=4;
const HANDLE INVALID_HANDLE_VALUE=reinterpret_cast<HANDLE>(-1);
const HANDLE directoryHandle=reinterpret_cast<HANDLE>(2);
struct TOKEN_USER { struct {PSID Sid;} User; };
struct ACE_HEADER { BYTE AceType,AceFlags; unsigned short AceSize; };
struct ACCESS_ALLOWED_ACE { ACE_HEADER Header; DWORD Mask,SidStart; };
struct ACL { unsigned short AceCount; ACCESS_ALLOWED_ACE aces[3]; };
using PACL=ACL*;
struct SECURITY_DESCRIPTOR { PSID owner; PACL acl; SECURITY_DESCRIPTOR_CONTROL control; };
using PSECURITY_DESCRIPTOR=SECURITY_DESCRIPTOR*;
struct SECURITY_ATTRIBUTES { DWORD nLength; void *lpSecurityDescriptor; BOOL bInheritHandle; };
struct BY_HANDLE_FILE_INFORMATION { DWORD dwFileAttributes; };
struct FILE_DISPOSITION_INFO { BOOL DeleteFile; };
static struct Scenario {
    bool tokenOk=true, descriptorOk=true, createOk=true, openOk=true, inspectOk=true,
        reparse=false, protectedAcl=true, wrongOwner=false, extraAce=false, inheritedAce=false;
    bool created=false, opened=false, closed=false, disposed=false;
    DWORD access=0, share=0, flags=0;
    SECURITY_DESCRIPTOR *descriptor=nullptr;
} state;
static DWORD userId=1001, otherId=1002;
HANDLE GetCurrentProcess(){return reinterpret_cast<HANDLE>(1);}
BOOL OpenProcessToken(HANDLE,DWORD,HANDLE *out){
    if(!state.tokenOk)return FALSE;*out=reinterpret_cast<HANDLE>(1);return TRUE;
}
BOOL CloseHandle(HANDLE h){if(h==directoryHandle)state.closed=true;return TRUE;}
BOOL GetTokenInformation(HANDLE,DWORD,void *out,DWORD size,DWORD *required){
    *required=sizeof(TOKEN_USER);
    if(size<*required)return FALSE;
    static_cast<TOKEN_USER *>(out)->User.Sid=&userId;
    return TRUE;
}
BOOL IsValidSid(PSID sid){return sid!=nullptr;}
BOOL CreateWellKnownSid(DWORD id,PSID,PSID out,DWORD *size){*static_cast<DWORD*>(out)=id;*size=sizeof(DWORD);return TRUE;}
BOOL EqualSid(PSID a,PSID b){return a&&b&&*static_cast<DWORD*>(a)==*static_cast<DWORD*>(b);}
DWORD GetLengthSid(PSID){return sizeof(DWORD);}
BOOL InitializeAcl(PACL acl,DWORD,DWORD){acl->AceCount=0;return TRUE;}
BOOL AddAccessAllowedAceEx(PACL acl,DWORD,DWORD flags,DWORD mask,PSID sid){
    auto &ace=acl->aces[acl->AceCount++];
    ace={{ACCESS_ALLOWED_ACE_TYPE,BYTE(flags),sizeof(ACCESS_ALLOWED_ACE)},mask,*static_cast<DWORD*>(sid)};
    return TRUE;
}
BOOL InitializeSecurityDescriptor(SECURITY_DESCRIPTOR*,DWORD){return state.descriptorOk;}
BOOL SetSecurityDescriptorOwner(SECURITY_DESCRIPTOR *sd,PSID sid,BOOL){sd->owner=sid;return TRUE;}
BOOL SetSecurityDescriptorDacl(SECURITY_DESCRIPTOR *sd,BOOL present,PACL acl,BOOL){sd->acl=acl;return present;}
BOOL SetSecurityDescriptorControl(SECURITY_DESCRIPTOR *sd,DWORD,DWORD flags){sd->control=flags;return TRUE;}
BOOL CreateDirectoryW(LPCWSTR,SECURITY_ATTRIBUTES *attributes){
    state.created=true;
    state.descriptor=static_cast<SECURITY_DESCRIPTOR *>(attributes->lpSecurityDescriptor);
    if(attributes->bInheritHandle || !(state.descriptor->control&SE_DACL_PROTECTED))
        std::abort();
    if(!EqualSid(state.descriptor->owner,&userId) || state.descriptor->acl->AceCount!=3)
        std::abort();
    for(DWORD i=0;i<state.descriptor->acl->AceCount;++i) {
        const auto &ace=state.descriptor->acl->aces[i];
        if(ace.Mask!=FILE_ALL_ACCESS || ace.Header.AceFlags!=(OBJECT_INHERIT_ACE|CONTAINER_INHERIT_ACE))
            std::abort();
    }
    return state.createOk;
}
DWORD GetLastError(){return 5;}
HANDLE CreateFileW(LPCWSTR,DWORD access,DWORD share,void*,DWORD,DWORD flags,void*){
    state.opened=true;state.access=access;state.share=share;state.flags=flags;
    return state.openOk?directoryHandle:INVALID_HANDLE_VALUE;
}
BOOL GetFileInformationByHandle(HANDLE,BY_HANDLE_FILE_INFORMATION *info){
    info->dwFileAttributes=FILE_ATTRIBUTE_DIRECTORY|(state.reparse?FILE_ATTRIBUTE_REPARSE_POINT:0);
    return state.inspectOk;
}
struct SecurityResult { SECURITY_DESCRIPTOR sd; ACL acl; };
DWORD GetSecurityInfo(HANDLE,DWORD,DWORD,PSID *owner,PSID*,PACL *acl,PACL*,PSECURITY_DESCRIPTOR *out){
    auto *result=new SecurityResult{*state.descriptor,*state.descriptor->acl};
    result->sd.acl=&result->acl;
    if(!state.protectedAcl)result->sd.control=0;
    if(state.wrongOwner)result->sd.owner=&otherId;
    if(state.extraAce)result->acl.AceCount=4;
    if(state.inheritedAce)result->acl.aces[0].Header.AceFlags|=0x10;
    *owner=result->sd.owner;*acl=result->sd.acl;*out=&result->sd;
    return ERROR_SUCCESS;
}
BOOL GetSecurityDescriptorControl(PSECURITY_DESCRIPTOR sd,SECURITY_DESCRIPTOR_CONTROL *control,DWORD *revision){
    *control=sd->control;*revision=1;return TRUE;
}
BOOL GetAce(PACL acl,DWORD index,void **out){*out=&acl->aces[index];return TRUE;}
void LocalFree(void *ptr){delete reinterpret_cast<SecurityResult*>(ptr);}
BOOL SetFileInformationByHandle(HANDLE h,DWORD kind,FILE_DISPOSITION_INFO *remove,DWORD){
    if(h!=directoryHandle||kind!=FileDispositionInfo||!remove->DeleteFile||state.closed)std::abort();
    state.disposed=true;return TRUE;
}
''' + impl + r'''
void require(bool v,const char *message){if(!v){qCritical("%s",message);std::exit(1);}}
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    QTemporaryDir root;
    require(root.isValid(),"temporary owned fixture missing");
    const QDir parent(root.path());
    const QString name=QStringLiteral("fixture.exe");
    state={};
    {
        UpdateStaging stage(parent,name);
        require(stage.isValid(),"valid staging refused");
        require(state.created&&state.opened&&!state.closed,"directory was not secured and pinned");
        require(state.share==(FILE_SHARE_READ|FILE_SHARE_WRITE),"directory shares delete");
        require((state.flags&(FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS))
              ==(FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS),"wrong directory open flags");
    }
    require(state.disposed&&state.closed,"cleanup not done by pinned handle");
    state={};
    { UpdateStaging stage(parent,name); stage.setAutoRemove(false); }
    require(!state.disposed&&state.closed,"handoff directory removed");
    state={};state.tokenOk=false;
    { UpdateStaging stage(parent,name); require(!stage.isValid()&&!state.created,"token failure ignored"); }
    state={};state.descriptorOk=false;
    { UpdateStaging stage(parent,name); require(!stage.isValid()&&!state.created,"ACL failure ignored"); }
    state={};state.createOk=false;
    { UpdateStaging stage(parent,name); require(!stage.isValid()&&!state.opened,"create failure ignored"); }
    state={};state.openOk=false;
    { UpdateStaging stage(parent,name); require(!stage.isValid(),"open failure ignored"); }
    for(int scenario=0;scenario<5;++scenario){
        state={};
        if(scenario==0)state.reparse=true;
        if(scenario==1)state.protectedAcl=false;
        if(scenario==2)state.wrongOwner=true;
        if(scenario==3)state.extraAce=true;
        if(scenario==4)state.inheritedAce=true;
        { UpdateStaging stage(parent,name); require(!stage.isValid(),"unverified directory accepted"); }
        require(state.closed&&!state.disposed,"unverified candidate was removed");
    }
    qInfo("Windows update directory ACL contract passed (mock only)");
}
'''

def flags(env, option):
    return shlex.split(os.environ.get(env) or subprocess.check_output(
        ["pkg-config", option, "Qt6Core"], text=True))
with TemporaryDirectory() as tmp:
    folder = Path(tmp)
    (folder / "stage.cpp").write_text(code)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    *flags("QT_CFLAGS", "--cflags"), str(folder / "stage.cpp"),
                    *flags("QT_LIBS", "--libs"), "-o", str(folder / "check")], check=True)
    subprocess.run([str(folder / "check")], check=True)
