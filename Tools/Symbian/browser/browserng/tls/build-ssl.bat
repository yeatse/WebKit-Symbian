@echo off
set EPOCROOT=\Nokia\devices\Nokia_Symbian_Belle_SDK_v1.0\
set SBS_GCCE441BIN=C:\Program Files\CodeSourcery\Sourcery G++ Lite\bin
set PATH=C:\Nokia\devices\Nokia_Symbian_Belle_SDK_v1.0\epoc32\tools\sbs\bin;C:\Nokia\devices\Nokia_Symbian_Belle_SDK_v1.0\epoc32\tools;%PATH%
C:
cd \work\ssl
del C:\work\ssl\ssl.dll
cd group
call sbs -b bld.inf -c armv5_urel_gcce4_4_1
del C:\work\ssl\ssl.dll.sym
C:/PROGRA~1/CODESO~1/SOURCE~1/bin/arm-none-symbianelf-g++.exe @C:/work/ssl/ssl.via 2>&1
elf2e32 --sid=0x10001842 --version=10.0 --capability=+all-tcb "--linkas=ssl{000a0000}[10001842].dll" --fpu=softvfp --targettype=DLL --output=C:/work/ssl/ssl.dll --elfinput=C:/work/ssl/ssl.dll.sym --uid1=0x10000079 --uid2=0x1000183d --uid3=0x10001842 --vid=0x70000001 --dlldata --definput=C:/work/ssl/eabi/sslu.def --ignorenoncallable --codepaging=default --datapaging=default --compressionmethod=inflate --defoutput=C:/work/ssl/out.def --dso=C:/work/ssl/ssl.dso "--libpath=C:/Nokia/devices/Nokia_Symbian_Belle_SDK_v1.0/epoc32/release/armv5/lib;C:/work/ssl/mbed"
dir C:\work\ssl\ssl.dll
