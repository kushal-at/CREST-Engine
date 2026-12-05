!include "MUI2.nsh"

!ifndef VERSION
  !define VERSION "0.1.0"
!endif
!ifndef ARCH
  !define ARCH "x64"
!endif
!ifndef STAGING_DIR
  !define STAGING_DIR "staging"
!endif
!ifndef OUT_FILE
  !define OUT_FILE "CREST-v0.1.0-windows-x64-setup.exe"
!endif

Name "CREST Engine v${VERSION} (${ARCH})"
OutFile "${OUT_FILE}"
!if "${ARCH}" == "x86"
  InstallDir "$PROGRAMFILES32\CREST"
!else
  InstallDir "$PROGRAMFILES64\CREST"
!endif
InstallDirRegKey HKLM "Software\CREST Engine" "InstallDir"
RequestExecutionLevel admin
Unicode True
SetCompressor /SOLID lzma

!define MUI_ABORTWARNING
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${STAGING_DIR}\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

Section "CREST Engine Runtime, Tools & Horizon City" SecMain
  SectionIn RO
  SetOutPath "$INSTDIR"
  File /r "${STAGING_DIR}\*"

  WriteRegStr HKLM "Software\CREST Engine" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CRESTEngine" "DisplayName" "CREST Game Engine v${VERSION} (${ARCH})"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CRESTEngine" "UninstallString" "$\"$INSTDIR\Uninstall.exe$\""
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CRESTEngine" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CRESTEngine" "Publisher" "CREST Engine Contributors"
  WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CRESTEngine" "NoModify" 1
  WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CRESTEngine" "NoRepair" 1

  CreateDirectory "$SMPROGRAMS\CREST Engine"
  IfFileExists "$INSTDIR\bin\crest_horizon_city.exe" 0 +2
    CreateShortcut "$SMPROGRAMS\CREST Engine\Horizon City.lnk" "$INSTDIR\bin\crest_horizon_city.exe" "" "" 0
  IfFileExists "$INSTDIR\bin\matrix_editor.exe" 0 +2
    CreateShortcut "$SMPROGRAMS\CREST Engine\CREST Matrix Editor.lnk" "$INSTDIR\bin\matrix_editor.exe" "" "" 0
  CreateShortcut "$SMPROGRAMS\CREST Engine\Uninstall CREST Engine.lnk" "$INSTDIR\Uninstall.exe"

  WriteUninstaller "$INSTDIR\Uninstall.exe"
SectionEnd

Section "Uninstall"
  Delete "$SMPROGRAMS\CREST Engine\Horizon City.lnk"
  Delete "$SMPROGRAMS\CREST Engine\CREST Matrix Editor.lnk"
  Delete "$SMPROGRAMS\CREST Engine\Uninstall CREST Engine.lnk"
  RMDir "$SMPROGRAMS\CREST Engine"

  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CRESTEngine"
  DeleteRegKey HKLM "Software\CREST Engine"

  RMDir /r "$INSTDIR"
SectionEnd
