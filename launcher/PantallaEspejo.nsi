; Pantalla Espejo 2.0 - Instalador para Windows (NSIS 3)
; Compila con (desde la raíz del staging):
;   makensis -DSRCDIR="../dist/package/Pantalla Espejo" -DICONFILE="../assets/PantallaEspejo.ico" launcher/PantallaEspejo.nsi
; (las rutas -D son relativas a la carpeta del script, launcher/, no al
; directorio actual)
;
; Instala en C:\Program Files\Pantalla Espejo, crea accesos directos en el
; menú Inicio y en el escritorio, y registra el desinstalador en el Panel
; de control. La configuración del usuario vive en
; %APPDATA%\Pantalla Espejo\ y no se borra al desinstalar.

!define APP_NAME "Pantalla Espejo"
!define APP_VERSION "2.0"
!define APP_PUBLISHER "TheD4avid"
!define APP_URL "https://github.com/TheD4avid/PantallaEspejo"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Pantalla Espejo"

!ifndef SRCDIR
  !define SRCDIR "dist/package/Pantalla Espejo"
!endif
!ifndef ICONFILE
  !define ICONFILE "assets/PantallaEspejo.ico"
!endif

Name "${APP_NAME} ${APP_VERSION}"
OutFile "../dist/Pantalla Espejo-Setup-2.0.exe"
InstallDir "$PROGRAMFILES64\${APP_NAME}"
InstallDirRegKey HKLM "${UNINSTALL_KEY}" "InstallLocation"
RequestExecutionLevel admin
Icon "${ICONFILE}"
UninstallIcon "${ICONFILE}"

!include "MUI2.nsh"
!define MUI_ABORTWARNING
!define MUI_ICON "${ICONFILE}"
!define MUI_UNICON "${ICONFILE}"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\PantallaEspejo-config.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Abrir Pantalla Espejo"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "Spanish"

Section "Instalar" SecInstall
  SetOutPath "$INSTDIR"
  File /r "${SRCDIR}\*.*"
  WriteUninstaller "$INSTDIR\Desinstalar.exe"

  CreateDirectory "$SMPROGRAMS\${APP_NAME}"
  CreateShortcut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\PantallaEspejo-config.exe"
  CreateShortcut "$SMPROGRAMS\${APP_NAME}\Desinstalar.lnk" "$INSTDIR\Desinstalar.exe"
  CreateShortcut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\PantallaEspejo-config.exe"

  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayName" "${APP_NAME} ${APP_VERSION}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "UninstallString" "$INSTDIR\Desinstalar.exe"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\PantallaEspejo-config.exe"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "Publisher" "${APP_PUBLISHER}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "URLInfoAbout" "${APP_URL}"
SectionEnd

Section "Uninstall"
  Delete "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\${APP_NAME}\Desinstalar.lnk"
  Delete "$DESKTOP\${APP_NAME}.lnk"
  RMDir "$SMPROGRAMS\${APP_NAME}"
  DeleteRegKey HKLM "${UNINSTALL_KEY}"
  RMDir /r "$INSTDIR"
SectionEnd
