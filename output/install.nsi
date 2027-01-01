; weasel installation script
!include FileFunc.nsh
!include LogicLib.nsh
!include MUI2.nsh
!include x64.nsh
!include winVer.nsh

Unicode true

;--------------------------------
; General

!ifndef WEASEL_VERSION
!define WEASEL_VERSION 0.1.0
!endif

!ifndef WEASEL_BUILD
!define WEASEL_BUILD 0
!endif

!ifndef RIMEFLOW_BUILD
!define RIMEFLOW_BUILD 0
!endif

!if ${RIMEFLOW_BUILD} == 1
!define PRODUCT_KEY "RimeFlow"
!define PRODUCT_NAME "RimeFlow"
!define SERVER_NAME "RimeFlowServer.exe"
!define START_MENU_DIR "RimeFlow"
!define START_MENU_NAME_ZH "行云笺"
!define START_MENU_NAME_EN "RimeFlow"
!define UNINSTALL_DISPLAY_NAME "行云笺 (RimeFlow)"
!define WEASEL_ROOT "$INSTDIR\input-method"
!else
!define PRODUCT_KEY "Weasel"
!define PRODUCT_NAME "小狼毫"
!define SERVER_NAME "WeaselServer.exe"
!define START_MENU_DIR "$(DISPLAYNAME)"
!define START_MENU_NAME_ZH "小狼毫"
!define START_MENU_NAME_EN "Weasel"
!define UNINSTALL_DISPLAY_NAME "$(DISPLAYNAME)"
!define WEASEL_ROOT "$INSTDIR\weasel-${WEASEL_VERSION}"
!endif
!define CONFIG_REG_KEY "Software\Rime\${PRODUCT_KEY}"
!define REG_UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${PRODUCT_KEY}"

Name "${PRODUCT_NAME} ${WEASEL_VERSION}"

; The file to write
OutFile "archives\weasel-${PRODUCT_VERSION}-installer.exe"

!ifdef RIMEFLOW_UNINSTALLER_SIGN_SCRIPT
!uninstfinalize 'powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "${RIMEFLOW_UNINSTALLER_SIGN_SCRIPT}" "%1"' = 0
!endif

VIProductVersion "${WEASEL_VERSION}.${WEASEL_BUILD}"
VIAddVersionKey /LANG=2052 "ProductName" "${PRODUCT_NAME}"
VIAddVersionKey /LANG=2052 "Comments" "Powered by RIME | 中州韻輸入法引擎"
VIAddVersionKey /LANG=2052 "CompanyName" "式恕堂"
VIAddVersionKey /LANG=2052 "LegalCopyright" "Copyleft RIME Developers"
VIAddVersionKey /LANG=2052 "FileDescription" "${PRODUCT_NAME}"
VIAddVersionKey /LANG=2052 "FileVersion" "${WEASEL_VERSION}"

!if ${RIMEFLOW_BUILD} == 1
!define MUI_ICON ..\resource\rimeflow\weasel.ico
!else
!define MUI_ICON ..\resource\weasel.ico
!endif
SetCompressor /SOLID lzma


; Request application privileges for Windows Vista
RequestExecutionLevel admin

;--------------------------------

; Pages

!insertmacro MUI_PAGE_LICENSE "LICENSE.txt"
!if ${RIMEFLOW_BUILD} != 1
!insertmacro MUI_PAGE_DIRECTORY
!endif
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_UNPAGE_FINISH

;--------------------------------

; Languages

!insertmacro MUI_LANGUAGE "TradChinese"
LangString DISPLAYNAME ${LANG_TRADCHINESE} "小狼毫輸入法"
LangString LNKFORMANUAL ${LANG_TRADCHINESE} "【${START_MENU_NAME_ZH}】說明書"
LangString LNKFORSETTING ${LANG_TRADCHINESE} "【${START_MENU_NAME_ZH}】輸入法設定"
LangString LNKFORDICT ${LANG_TRADCHINESE} "【${START_MENU_NAME_ZH}】用戶詞典管理"
LangString LNKFORSYNC ${LANG_TRADCHINESE} "【${START_MENU_NAME_ZH}】用戶資料同步"
LangString LNKFORDEPLOY ${LANG_TRADCHINESE} "【${START_MENU_NAME_ZH}】重新部署"
LangString LNKFORSERVER ${LANG_TRADCHINESE} "${START_MENU_NAME_ZH}算法服務"
LangString LNKFORUSERFOLDER ${LANG_TRADCHINESE} "【${START_MENU_NAME_ZH}】用戶文件夾"
LangString LNKFORAPPFOLDER ${LANG_TRADCHINESE} "【${START_MENU_NAME_ZH}】程序文件夾"
LangString LNKFORUPDATER ${LANG_TRADCHINESE} "【${START_MENU_NAME_ZH}】檢查新版本"
LangString LNKFORSETUP ${LANG_TRADCHINESE} "【${START_MENU_NAME_ZH}】安裝選項"
LangString LNKFORUNINSTALL ${LANG_TRADCHINESE} "卸載${START_MENU_NAME_ZH}"
LangString CONFIRMATION ${LANG_TRADCHINESE} "安裝前，請先卸載舊版本的小狼毫。$\n$\n按下「確定」移除舊版本，按下「取消」放棄本次安裝。"
LangString SYSTEMVERSIONNOTOK ${LANG_TRADCHINESE} "您的系统不被支持，最低系統要求:Windows 8.1!"
LangString AUTOCHKUPDATE ${LANG_TRADCHINESE} "自動檢查版本更新？"

!insertmacro MUI_LANGUAGE "SimpChinese"
LangString DISPLAYNAME ${LANG_SIMPCHINESE} "小狼毫输入法"
LangString LNKFORMANUAL ${LANG_SIMPCHINESE} "【${START_MENU_NAME_ZH}】说明书"
LangString LNKFORSETTING ${LANG_SIMPCHINESE} "【${START_MENU_NAME_ZH}】输入法设定"
LangString LNKFORDICT ${LANG_SIMPCHINESE} "【${START_MENU_NAME_ZH}】用户词典管理"
LangString LNKFORSYNC ${LANG_SIMPCHINESE} "【${START_MENU_NAME_ZH}】用户资料同步"
LangString LNKFORDEPLOY ${LANG_SIMPCHINESE} "【${START_MENU_NAME_ZH}】重新部署"
LangString LNKFORSERVER ${LANG_SIMPCHINESE} "${START_MENU_NAME_ZH}算法服务"
LangString LNKFORUSERFOLDER ${LANG_SIMPCHINESE} "【${START_MENU_NAME_ZH}】用户文件夹"
LangString LNKFORAPPFOLDER ${LANG_SIMPCHINESE} "【${START_MENU_NAME_ZH}】程序文件夹"
LangString LNKFORUPDATER ${LANG_SIMPCHINESE} "【${START_MENU_NAME_ZH}】检查新版本"
LangString LNKFORSETUP ${LANG_SIMPCHINESE} "【${START_MENU_NAME_ZH}】安装选项"
LangString LNKFORUNINSTALL ${LANG_SIMPCHINESE} "卸载${START_MENU_NAME_ZH}"
LangString CONFIRMATION ${LANG_SIMPCHINESE} '安装前，请先卸载旧版本的小狼毫。$\n$\n点击 "确定" 移除旧版本，或点击 "取消" 放弃本次安装。'
LangString SYSTEMVERSIONNOTOK ${LANG_SIMPCHINESE} "您的系統不被支持，最低系统要求:Windows 8.1!"
LangString AUTOCHKUPDATE ${LANG_SIMPCHINESE} "自动检查版本更新？"

!insertmacro MUI_LANGUAGE "English"
LangString DISPLAYNAME ${LANG_ENGLISH} "Weasel"
LangString LNKFORMANUAL ${LANG_ENGLISH} "${START_MENU_NAME_EN} Manual"
LangString LNKFORSETTING ${LANG_ENGLISH} "${START_MENU_NAME_EN} Settings"
LangString LNKFORDICT ${LANG_ENGLISH} "${START_MENU_NAME_EN} Dictionary Manager"
LangString LNKFORSYNC ${LANG_ENGLISH} "${START_MENU_NAME_EN} Sync User Profile"
LangString LNKFORDEPLOY ${LANG_ENGLISH} "${START_MENU_NAME_EN} Deploy"
LangString LNKFORSERVER ${LANG_ENGLISH} "${START_MENU_NAME_EN} Server"
LangString LNKFORUSERFOLDER ${LANG_ENGLISH} "${START_MENU_NAME_EN} User Folder"
LangString LNKFORAPPFOLDER ${LANG_ENGLISH} "${START_MENU_NAME_EN} App Folder"
LangString LNKFORUPDATER ${LANG_ENGLISH} "${START_MENU_NAME_EN} Check for Updates"
LangString LNKFORSETUP ${LANG_ENGLISH} "${START_MENU_NAME_EN} Installation Preference"
LangString LNKFORUNINSTALL ${LANG_ENGLISH} "Uninstall ${START_MENU_NAME_EN}"
LangString CONFIRMATION ${LANG_ENGLISH} "Before installation, please uninstall the old version of Weasel.$\n$\nPress 'OK' to remove the old version, or 'Cancel' to abort installation."
LangString SYSTEMVERSIONNOTOK ${LANG_ENGLISH} "Your system not supported, minimium system required: Windows 8.1!"
LangString AUTOCHKUPDATE ${LANG_ENGLISH} "Automatically check for updates?"

;--------------------------------

!if ${RIMEFLOW_BUILD} == 1
!macro GetRimeFlowProgramDir target
  ${If} ${RunningX64}
  ${OrIf} ${IsNativeARM64}
    StrCpy ${target} "$PROGRAMFILES64\RimeFlow"
  ${Else}
    StrCpy ${target} "$PROGRAMFILES\RimeFlow"
  ${EndIf}
!macroend

!macro RequireRealDirectory path
  System::Call 'kernel32::GetFileAttributesW(w "${path}") i .r7'
  ${If} $7 != -1
    IntOp $7 $7 & 0x400
    ${If} $7 != 0
      SetErrorLevel 1
      Abort "The RimeFlow installation directory must not be a filesystem redirect."
    ${EndIf}
  ${EndIf}
!macroend
!endif

Function .onInit
  ; if not version >= 8.1, quit and MessageBox(if not silent)
  ${IfNot} ${AtLeastWin8.1}
    IfSilent toquit
    MessageBox MB_OK '$(SYSTEMVERSIONNOTOK)'
toquit:
    Quit
  ${EndIf}

  !if ${RIMEFLOW_BUILD} != 1
  ReadRegStr $R0 HKLM "${CONFIG_REG_KEY}" "InstallDir"
  StrCmp $R0 "" 0 skip
  ; The default installation directory
  ; install x64 build for NativeARM64_WINDOWS11 and NativeAMD64_WINDOWS11
  ${If} ${AtLeastWin11} ; Windows 11 and above
    ${If} ${IsNativeARM64}
      StrCpy $INSTDIR "$PROGRAMFILES64\Rime"
    ${ElseIf} ${IsNativeAMD64}
      StrCpy $INSTDIR "$PROGRAMFILES64\Rime"
    ${Else}
      StrCpy $INSTDIR "$PROGRAMFILES\Rime"
    ${Endif}
  ; install x64 build for NativeAMD64_BELLOW_WINDOWS11
  ${Else} ; Windows 10 or bellow
    ${If} ${IsNativeAMD64}
      StrCpy $INSTDIR "$PROGRAMFILES64\Rime"
    ${Else}
      StrCpy $INSTDIR "$PROGRAMFILES\Rime"
    ${Endif}
  ${Endif}
skip:
  ReadRegStr $R0 HKLM \
  "Software\Microsoft\Windows\CurrentVersion\Uninstall\Weasel" \
  "UninstallString"
  StrCmp $R0 "" done

  StrCpy $0 "Upgrade"
  IfSilent uninst 0
  MessageBox MB_OKCANCEL|MB_ICONINFORMATION "$(CONFIRMATION)" IDOK uninst
  Abort

uninst:
  ; Backup data directory from previous installation, user files may exist
  ReadRegStr $R1 HKLM SOFTWARE\Rime\Weasel "WeaselRoot"
  StrCmp $R1 "" call_uninstaller
  IfFileExists $R1\data\*.* 0 call_uninstaller
  CreateDirectory $TEMP\weasel-backup
  CopyFiles $R1\data\*.* $TEMP\weasel-backup
  ; Generated subdirectories are replaced by the new installer.
  Delete "$TEMP\weasel-backup\preview\*.*"
  RMDir "$TEMP\weasel-backup\preview"
  Delete "$TEMP\weasel-backup\opencc\*.*"
  RMDir "$TEMP\weasel-backup\opencc"

call_uninstaller:
  StrCmp $R1 "" cleanup_upgrade_registry
  ExecWait '"$R1\WeaselServer.exe" /quit'
cleanup_upgrade_registry:
  ; Keep TSF profiles during upgrades so Windows does not add a default IME.
  ; Remove registry keys
  DeleteRegKey HKLM SOFTWARE\Rime\Weasel
  DeleteRegKey /ifempty HKLM SOFTWARE\Rime
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Weasel"
  ; don't redirect on 64 bit system for auto run setting
  ${If} ${IsNativeARM64}
    SetRegView 64
  ${ElseIf} ${IsNativeAMD64}
    SetRegView 64
  ${Endif}
  DeleteRegValue HKLM "Software\Microsoft\Windows\CurrentVersion\Run" "WeaselServer"
  ; recover back to 32bit view
  SetRegView 32
  ; Remove files and uninstaller
  StrCmp $R1 "" cleanup_upgrade_shortcuts
  Delete  "$R1\data\opencc\*.*"
  Delete  "$R1\data\preview\*.*"
  Delete  "$R1\data\*.*"
  Delete  "$R1\*.*"
  RMDir   "$R1\data\opencc"
  RMDir   "$R1\data\preview"
  RMDir /r "$R1\data\lua"
  RMDir /r "$R1\data\cn_dicts"
  RMDir /r "$R1\data\en_dicts"
  RMDir   "$R1\data"
  RMDir /r "$R1\licenses"
  RMDir   "$R1"
  IfFileExists "$R1\*.*" 0 cleanup_upgrade_shortcuts
  SetRebootFlag true
cleanup_upgrade_shortcuts:
  SetShellVarContext all
  Delete  "$SMPROGRAMS\${START_MENU_DIR}\*.*"
  RMDir  "$SMPROGRAMS\${START_MENU_DIR}"
  Sleep 800

done:
!endif
FunctionEnd

; Registry key to check for directory (so if you install again, it will
; overwrite the old one automatically)
!if ${RIMEFLOW_BUILD} != 1
InstallDirRegKey HKLM "${CONFIG_REG_KEY}" "InstallDir"
!endif

; The stuff to install
Section "Weasel"

  SectionIn RO

!if ${RIMEFLOW_BUILD} == 1
  ; The payload always goes to its own root, including when /D was supplied.
  !insertmacro GetRimeFlowProgramDir $INSTDIR
  !insertmacro RequireRealDirectory "$INSTDIR"
  !insertmacro RequireRealDirectory "${WEASEL_ROOT}"
!endif

  ; Write the new installation path into the registry
  ; redirect on 64 bit system
  ; HKLM SOFTWARE\WOW6432Node\Rime\Weasel "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "${CONFIG_REG_KEY}" "InstallDir" "$INSTDIR"

  ; Reset INSTDIR for the new version
  StrCpy $INSTDIR "${WEASEL_ROOT}"

  ; Do not launch the old server again after removing its dependencies.
  ${If} $0 != "Upgrade"
    IfFileExists "$INSTDIR\${SERVER_NAME}" 0 +2
    ExecWait '"$INSTDIR\${SERVER_NAME}" /quit'
  ${EndIf}

!if ${RIMEFLOW_BUILD} == 1
  SetOverwrite on
!else
  SetOverwrite try
!endif
  ; Set output path to the installation directory.
  SetOutPath $INSTDIR

!if ${RIMEFLOW_BUILD} != 1
  IfFileExists $TEMP\weasel-backup\*.* 0 program_files
  CreateDirectory $INSTDIR\data
  CopyFiles $TEMP\weasel-backup\*.* $INSTDIR\data
  RMDir /r $TEMP\weasel-backup

program_files:
!endif
  File "LICENSE.txt"
  File "README.txt"
  File "7-zip-license.txt"
  File "7z.dll"
  File "7z.exe"
  File "COPYING-curl.txt"
  File "curl.exe"
  File "curl-ca-bundle.crt"
!if ${RIMEFLOW_BUILD} == 1
  File /oname=rime-install.bat "..\scripts\rimeflow-install.bat"
  File /oname=rimeflow-recipe-installer.bat "rime-install.bat"
  File /oname=rime-install-config.bat "..\scripts\rimeflow-install-config.bat"
!else
  File "rime-install.bat"
  File "rime-install-config.bat"
  File "start_service.bat"
  File "stop_service.bat"
!endif
  File "weasel.dll"
  ${If} ${RunningX64}
    File "weaselx64.dll"
  ${EndIf}
  ${If} ${IsNativeARM64}
    File /nonfatal "weaselARM.dll"
    File /nonfatal "weaselARM64.dll"
    File /nonfatal "weaselARM64X.dll"
  ${EndIf}
  ; install x64 build for NativeARM64_WINDOWS11 and NativeAMD64_WINDOWS11
  ${If} ${AtLeastWin11} ; Windows 11 and above
    ${If} ${IsNativeARM64}
      File "WeaselDeployer.exe"
      File /oname=${SERVER_NAME} "WeaselServer.exe"
      File "rime.dll"
      File "WinSparkle.dll"
      !if ${RIMEFLOW_BUILD} == 1
      File "rimeflow_sync_core.dll"
      File "WebView2Loader.dll"
      !endif
    ${ElseIf} ${IsNativeAMD64}
      File "WeaselDeployer.exe"
      File /oname=${SERVER_NAME} "WeaselServer.exe"
      File "rime.dll"
      File "WinSparkle.dll"
      !if ${RIMEFLOW_BUILD} == 1
      File "rimeflow_sync_core.dll"
      File "WebView2Loader.dll"
      !endif
    ${Else}
      File "Win32\WeaselDeployer.exe"
      File /oname=${SERVER_NAME} "Win32\WeaselServer.exe"
      File "Win32\rime.dll"
      File "Win32\WinSparkle.dll"
      !if ${RIMEFLOW_BUILD} == 1
      File "Win32\rimeflow_sync_core.dll"
      File "Win32\WebView2Loader.dll"
      !endif
    ${Endif}
  ; install x64 build for NativeAMD64_BELLOW_WINDOWS11
  ${Else} ; Windows 10 or bellow
    ${If} ${IsNativeAMD64}
      File "WeaselDeployer.exe"
      File /oname=${SERVER_NAME} "WeaselServer.exe"
      File "rime.dll"
      File "WinSparkle.dll"
      !if ${RIMEFLOW_BUILD} == 1
      File "rimeflow_sync_core.dll"
      File "WebView2Loader.dll"
      !endif
    ${Else}
      File "Win32\WeaselDeployer.exe"
      File /oname=${SERVER_NAME} "Win32\WeaselServer.exe"
      File "Win32\rime.dll"
      File "Win32\WinSparkle.dll"
      !if ${RIMEFLOW_BUILD} == 1
      File "Win32\rimeflow_sync_core.dll"
      File "Win32\WebView2Loader.dll"
      !endif
    ${Endif}
  ${Endif}

  File "WeaselSetup.exe"
  File "WeaselLanguageProfile.ps1"
  ; shared data files
  SetOutPath $INSTDIR\data
  File "data\*.yaml"
  File /nonfatal "data\*.txt"
  File /nonfatal "data\*.gram"
  ; opencc data files
  SetOutPath $INSTDIR\data\opencc
  File "data\opencc\*.json"
  File "data\opencc\*.ocd*"
  File /nonfatal "data\opencc\*.txt"
  ; rime-ice resource directories (present in RimeFlow builds)
  SetOutPath $INSTDIR\data\lua
  File /nonfatal /r "data\lua\*.*"
  SetOutPath $INSTDIR\data\cn_dicts
  File /nonfatal /r "data\cn_dicts\*.*"
  SetOutPath $INSTDIR\data\en_dicts
  File /nonfatal /r "data\en_dicts\*.*"
  SetOutPath $INSTDIR\data\rimeflow_extensions
  File /nonfatal /r "data\rimeflow_extensions\*.*"
  SetOutPath $INSTDIR\data\rimeflow
  File /nonfatal "data\rimeflow\dictionaries.json"
  ; shared appearance settings UI (RimeFlow builds)
  !if ${RIMEFLOW_BUILD} == 1
  SetOutPath $INSTDIR\data\settings-ui\v1
  File "data\settings-ui\v1\index.html"
  File "data\settings-ui\v1\manifest.json"
  !endif
  ; third-party notices and license metadata
  SetOutPath $INSTDIR\licenses
  File /nonfatal /r "licenses\*.*"

  SetOutPath $INSTDIR

!if ${RIMEFLOW_BUILD} == 1
  ; Allow LAN direct sync only on the Windows "Private" network profile.
  ; Public and Domain profiles are intentionally left untouched.
  DetailPrint "Configuring RimeFlow LAN direct firewall rules (Private profile only)..."
  nsExec::ExecToLog 'netsh advfirewall firewall delete rule name="RimeFlow LAN Direct TCP 49871"'
  Pop $0
  nsExec::ExecToLog 'netsh advfirewall firewall delete rule name="RimeFlow LAN Direct UDP 49872"'
  Pop $0
  nsExec::ExecToLog 'netsh advfirewall firewall add rule name="RimeFlow LAN Direct TCP 49871" dir=in action=allow program="$INSTDIR\${SERVER_NAME}" protocol=TCP localport=49871 profile=private enable=yes'
  Pop $0
  ${If} $0 != "0"
    DetailPrint "Warning: RimeFlow TCP firewall rule could not be added: $0"
  ${EndIf}
  nsExec::ExecToLog 'netsh advfirewall firewall add rule name="RimeFlow LAN Direct UDP 49872" dir=in action=allow program="$INSTDIR\${SERVER_NAME}" protocol=UDP localport=49872 profile=private enable=yes'
  Pop $0
  ${If} $0 != "0"
    DetailPrint "Warning: RimeFlow UDP firewall rule could not be added: $0"
  ${EndIf}
!endif

  ; test /T flag for zh_TW locale
  StrCpy $R2 "/i"
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/S" $R1
  IfErrors +2 0
  StrCpy $R2 "/s"
  ${GetOptions} $R0 "/T" $R1
  IfErrors +2 0
  StrCpy $R2 "/t"

  ExecWait '"$INSTDIR\WeaselSetup.exe" $R2' $R3
!if ${RIMEFLOW_BUILD} == 1
  ${If} $R3 != 0
    SetErrorLevel $R3
    Abort "RimeFlow TSF registration failed."
  ${EndIf}
!endif

  ; Write the uninstall keys for Windows
  WriteRegStr HKLM "${REG_UNINST_KEY}" "DisplayName" "${UNINSTALL_DISPLAY_NAME}"
  WriteRegStr HKLM "${REG_UNINST_KEY}" "DisplayIcon" '"$INSTDIR\${SERVER_NAME}"'
  WriteRegStr HKLM "${REG_UNINST_KEY}" "DisplayVersion" "${WEASEL_VERSION}.${WEASEL_BUILD}"
  WriteRegStr HKLM "${REG_UNINST_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${REG_UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${REG_UNINST_KEY}" "Publisher" "式恕堂"
  WriteRegStr HKLM "${REG_UNINST_KEY}" "URLInfoAbout" "https://rime.im/"
  WriteRegStr HKLM "${REG_UNINST_KEY}" "HelpLink" "https://rime.im/docs/"
  WriteRegDWORD HKLM "${REG_UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${REG_UNINST_KEY}" "NoRepair" 1
  WriteUninstaller "$INSTDIR\uninstall.exe"

  ; run as user...
  IfSilent deploy_silently
  ExecWait "$INSTDIR\WeaselDeployer.exe /install"
  GoTo deploy_done

  deploy_silently:
  ExecWait "$INSTDIR\WeaselDeployer.exe /deploy"
  deploy_done:

  ; don't redirect on 64 bit system for auto run setting
  ${If} ${IsNativeARM64}
    SetRegView 64
  ${ElseIf} ${IsNativeAMD64}
    SetRegView 64
  ${Endif}
  ; Write autorun key
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Run" "${PRODUCT_KEY}Server" "$INSTDIR\${SERVER_NAME}"
  ; Start WeaselServer
  Exec "$INSTDIR\${SERVER_NAME}"

  ; option CheckForUpdates
  IfSilent DisableAutoCheckUpdate
  MessageBox MB_YESNO|MB_ICONINFORMATION "$(AUTOCHKUPDATE)" IDYES EnableAutoCheckUpdate
  DisableAutoCheckUpdate:
  WriteRegStr HKCU "${CONFIG_REG_KEY}\Updates" "CheckForUpdates" "0"
  GoTo end
  EnableAutoCheckUpdate:
  WriteRegStr HKCU "${CONFIG_REG_KEY}\Updates" "CheckForUpdates" "1"
  end:

SectionEnd

; Optional section (can be disabled by the user)
Section "Start Menu Shortcuts"
  SetShellVarContext all
  CreateDirectory "$SMPROGRAMS\${START_MENU_DIR}"
  CreateShortCut "$SMPROGRAMS\${START_MENU_DIR}\$(LNKFORMANUAL).lnk" "$INSTDIR\README.txt"
  CreateShortCut "$SMPROGRAMS\${START_MENU_DIR}\$(LNKFORSETTING).lnk" "$INSTDIR\${SERVER_NAME}" "/settings" "$SYSDIR\shell32.dll" 21
  CreateShortCut "$SMPROGRAMS\${START_MENU_DIR}\$(LNKFORDICT).lnk" "$INSTDIR\WeaselDeployer.exe" "/dict" "$SYSDIR\shell32.dll" 6
  CreateShortCut "$SMPROGRAMS\${START_MENU_DIR}\$(LNKFORSYNC).lnk" "$INSTDIR\WeaselDeployer.exe" "/sync" "$SYSDIR\shell32.dll" 26
  CreateShortCut "$SMPROGRAMS\${START_MENU_DIR}\$(LNKFORDEPLOY).lnk" "$INSTDIR\WeaselDeployer.exe" "/deploy" "$SYSDIR\shell32.dll" 144
  CreateShortCut "$SMPROGRAMS\${START_MENU_DIR}\$(LNKFORSERVER).lnk" "$INSTDIR\${SERVER_NAME}" "" "$INSTDIR\${SERVER_NAME}" 0
  CreateShortCut "$SMPROGRAMS\${START_MENU_DIR}\$(LNKFORUSERFOLDER).lnk" "$INSTDIR\${SERVER_NAME}" "/userdir" "$SYSDIR\shell32.dll" 126
  CreateShortCut "$SMPROGRAMS\${START_MENU_DIR}\$(LNKFORAPPFOLDER).lnk" "$INSTDIR\${SERVER_NAME}" "/weaseldir" "$SYSDIR\shell32.dll" 19
  CreateShortCut "$SMPROGRAMS\${START_MENU_DIR}\$(LNKFORUPDATER).lnk" "$INSTDIR\${SERVER_NAME}" "/update" "$SYSDIR\shell32.dll" 13
  CreateShortCut "$SMPROGRAMS\${START_MENU_DIR}\$(LNKFORSETUP).lnk" "$INSTDIR\WeaselSetup.exe" "" "$SYSDIR\shell32.dll" 162
  CreateShortCut "$SMPROGRAMS\${START_MENU_DIR}\$(LNKFORUNINSTALL).lnk" "$INSTDIR\uninstall.exe" "" "$INSTDIR\uninstall.exe" 0

SectionEnd

;--------------------------------

; Uninstaller

!if ${RIMEFLOW_BUILD} == 1
Function un.onInit
  !insertmacro GetRimeFlowProgramDir $R1
  !insertmacro RequireRealDirectory "$R1"
  StrCpy $R1 "$R1\input-method"
  ReadRegStr $R0 HKLM "${REG_UNINST_KEY}" "InstallLocation"
  ${If} $R0 != $R1
  ${OrIf} $INSTDIR != $R1
    SetErrorLevel 1
    Abort "RimeFlow uninstaller does not match the registered installation."
  ${EndIf}
  !insertmacro RequireRealDirectory "$INSTDIR"
FunctionEnd
!endif

Section "Uninstall"

  ExecWait '"$INSTDIR\${SERVER_NAME}" /quit'

!if ${RIMEFLOW_BUILD} == 1
  ; Remove only the exact Private-profile LAN direct rules created by install.
  nsExec::ExecToLog 'netsh advfirewall firewall delete rule name="RimeFlow LAN Direct TCP 49871"'
  Pop $0
  nsExec::ExecToLog 'netsh advfirewall firewall delete rule name="RimeFlow LAN Direct UDP 49872"'
  Pop $0
!endif

  ExecWait '"$INSTDIR\WeaselSetup.exe" /u' $R3
!if ${RIMEFLOW_BUILD} == 1
  ${If} $R3 != 0
    SetErrorLevel $R3
    Abort "RimeFlow TSF unregistration failed."
  ${EndIf}
!endif

  ; Remove registry keys
  DeleteRegKey HKLM "${CONFIG_REG_KEY}"
!if ${RIMEFLOW_BUILD} != 1
  DeleteRegKey /ifempty HKLM SOFTWARE\Rime
!endif
  DeleteRegKey HKLM "${REG_UNINST_KEY}"
  ; don't redirect on 64 bit system for auto run setting
  ${If} ${IsNativeARM64}
    SetRegView 64
  ${ElseIf} ${IsNativeAMD64}
    SetRegView 64
  ${Endif}
  DeleteRegValue HKLM "Software\Microsoft\Windows\CurrentVersion\Run" "${PRODUCT_KEY}Server"

  ; Remove files and uninstaller
  SetOutPath $TEMP
  Delete  "$INSTDIR\data\opencc\*.*"
  Delete  "$INSTDIR\data\preview\*.*"
  Delete  "$INSTDIR\data\*.*"
  Delete  "$INSTDIR\*.*"
  RMDir  "$INSTDIR\data\opencc"
  RMDir  "$INSTDIR\data\preview"
  RMDir /r "$INSTDIR\data\lua"
  RMDir /r "$INSTDIR\data\cn_dicts"
  RMDir /r "$INSTDIR\data\en_dicts"
  RMDir /r "$INSTDIR\data\rimeflow_extensions"
  RMDir /r "$INSTDIR\data\rimeflow"
  RMDir /r "$INSTDIR\data\settings-ui"
  RMDir  "$INSTDIR\data"
  RMDir /r "$INSTDIR\licenses"
  RMDir  "$INSTDIR"
  IfFileExists "$INSTDIR\*.*" 0 uninstall_files_clean
  SetRebootFlag true
  StrCpy $R3 1
uninstall_files_clean:
  SetShellVarContext all
  Delete  "$SMPROGRAMS\${START_MENU_DIR}\*.*"
  RMDir  "$SMPROGRAMS\${START_MENU_DIR}"

  StrCmp $R3 0 +2
    SetErrorLevel $R3

SectionEnd
