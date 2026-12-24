#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify the order of actual explorerOrder calls using a COM test double."""

import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

repo = Path(os.environ["EXPLORER_ORDER_REPO"]) if "EXPLORER_ORDER_REPO" in os.environ else Path(__file__).resolve().parents[2]
source = (repo / "modules/gui/qt/terrikon/explorer_order.cpp").read_text()
start = source.find("class ComApartment")
if start < 0:
    start = source.index("template <typename T> struct Com")
s = source[start:source.index("QString cleanKey")]
start = source.index("QStringList explorerOrder(const QString &folder)")
t = source[start:source.index("#else\nQStringList", start)]

pre=r"""
#include <cassert>
using HRESULT=int; constexpr int RPC_E_CHANGED_MODE=-1, S_OK=0, COINIT_APARTMENTTHREADED=0;
bool SUCCEEDED(int h){return h>=0;} int result, depth, creates, releases;
int CoInitializeEx(void*,int){if(SUCCEEDED(result)) ++depth; return result;}
void CoUninitialize(){assert(depth); --depth;}
struct QString{}; struct QStringList{};
QString cleanKey(QString s){return s;}
struct IDispatch {void Release(){ assert(depth); }};
struct VARIANT{int vt; long lVal;};
void VariantInit(VARIANT*){} constexpr int VT_I4=0;
struct IShellWindows{
 void Release(){assert(depth); ++releases;}
 void get_Count(long *n){*n=0;}
 int Item(VARIANT,IDispatch**){return -1;}
} shell;
constexpr int CLSID_ShellWindows=0, CLSCTX_ALL=0, IID_IShellWindows=0;
int CoCreateInstance(int,void*,int,int,void **out){++creates; *out=&shell; return 0;}
bool viewOrder(IDispatch*,QString,QStringList&){return false;}
"""
post=r"""
int main(){
 explorerOrder({}); assert(depth==0 && creates==1 && releases==1);
 result=1; depth=1; explorerOrder({}); assert(depth==1 && creates==2 && releases==2);
 result=RPC_E_CHANGED_MODE; explorerOrder({}); assert(depth==1 && creates==3 && releases==3);
 result=-2; depth=0; explorerOrder({}); assert(depth==0 && creates==3 && releases==3);
}
"""
with TemporaryDirectory() as work:
    root = Path(work)
    (root / "order.cpp").write_text(pre + s + t + post)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17",
                    str(root / "order.cpp"), "-o", str(root / "check")], check=True)
    subprocess.run([str(root / "check")], check=True)
