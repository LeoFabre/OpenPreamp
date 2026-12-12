; Windows installer for OpenPreamp (Inno Setup 6). The Windows counterpart of scripts/macos-pkg.
; Adapted from dpx-njd's Siren.iss: one component (the app), no plug-in formats, no admin
; privileges needed ({autopf} resolves to Program Files for an admin, to the per-user folder
; otherwise). Unsigned: no Authenticode certificate, so SmartScreen warns at first launch.
;
;   iscc /DAppVersion=0.1.0 /DProducts=build\out /DLicenseTxt=<license.txt> /DNoticeTxt=<NOTICE>
;        /DWebView2Setup=<MicrosoftEdgeWebview2Setup.exe> /O<out> resources\installer\OpenPreamp.iss
;
; WebView2Setup: Microsoft's Evergreen bootstrapper (~2 MB, downloaded and signature-checked by CI). It runs
; only when the WebView2 runtime is missing (spec 2026-12-01 D6), silently, per-user without elevation (per-
; machine with it); it downloads the runtime, so it needs the network. If it fails the install still
; completes and the app says what is missing at launch (Platform_win.cpp, ensureWebViewRuntime).
;
; Products must hold OpenPreamp.exe, nexus-bridge.exe and dist\ (the SPA) — the bundled layout the
; app resolves next to its executable. LicenseTxt: a copy of LICENSE in UTF-8 WITH BOM (without the
; BOM Inno reads ANSI and the dashes break). Pure ASCII file: Inno reads a .iss as UTF-8 only with a BOM.

#ifndef AppVersion
  #error "AppVersion missing: /DAppVersion=x.y.z"
#endif
#ifndef Products
  #error "Products missing: /DProducts=<folder holding OpenPreamp.exe, nexus-bridge.exe, dist\>"
#endif
#ifndef LicenseTxt
  #error "LicenseTxt missing: /DLicenseTxt=<LICENSE in UTF-8 with BOM>"
#endif
#ifndef NoticeTxt
  #error "NoticeTxt missing: /DNoticeTxt=<desktop/NOTICE> (third-party notices, zlib clause 2 — shipped with the app)"
#endif
#ifndef WebView2Setup
  #error "WebView2Setup missing: /DWebView2Setup=<MicrosoftEdgeWebview2Setup.exe> (the Evergreen bootstrapper)"
#endif
#if !FileExists(WebView2Setup)
  #error "WebView2Setup: file not found"
#endif
#if !FileExists(AddBackslash(Products) + "OpenPreamp.exe")
  #error "OpenPreamp.exe absent from Products"
#endif
#if !FileExists(AddBackslash(Products) + "nexus-bridge.exe")
  #error "nexus-bridge.exe absent from Products: the bundled layout is incomplete (NEXUS_BRIDGE_BINARY not staged?)"
#endif
#if !DirExists(AddBackslash(Products) + "dist")
  #error "dist\ absent from Products: the SPA was not staged (NEXUS_SPA_DIST?)"
#endif

[Setup]
; FROZEN. Windows finds the previous installation by this id: changing it would make two OpenPreamps
; coexist and the old one uninstallable by an update.
AppId={{9883601C-4811-449D-88B5-FD843675C24C}
AppName=OpenPreamp
AppVersion={#AppVersion}
AppVerName=OpenPreamp {#AppVersion}
AppPublisher=OpenPreamp
AppPublisherURL=https://github.com/LeoFabre/OpenPreamp
AppCopyright=Copyright 2026 Leo Fabre
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\OpenPreamp
DefaultGroupName=OpenPreamp
DisableProgramGroupPage=yes
LicenseFile={#LicenseTxt}
SetupIconFile=..\OpenPreamp.ico
UninstallDisplayIcon={app}\OpenPreamp.exe
OutputBaseFilename=OpenPreamp-{#AppVersion}-setup
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ShowLanguageDialog=auto

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#Products}\OpenPreamp.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Products}\nexus-bridge.exe"; DestDir: "{app}"; Flags: ignoreversion
#if FileExists(AddBackslash(Products) + "WinSparkle.dll")
; The self-update (desktop/src/Updater.h), present when the app was built with OPENPREAMP_UPDATER=ON.
Source: "{#Products}\WinSparkle.dll"; DestDir: "{app}"; Flags: ignoreversion
#endif
Source: "{#Products}\dist\*"; DestDir: "{app}\dist"; Flags: ignoreversion recursesubdirs createallsubdirs
; The licence text and the third-party notices travel with every copy (PolyForm Shield "Notices";
; zlib clause 2 for the altered iPlug2 files; the ASIO mention once -DOPENPREAMP_ASIO=ON — D8 §3.1.b).
Source: "{#LicenseTxt}"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#NoticeTxt}"; DestDir: "{app}"; DestName: "NOTICE.txt"; Flags: ignoreversion
Source: "{#WebView2Setup}"; DestDir: "{tmp}"; DestName: "MicrosoftEdgeWebview2Setup.exe"; Flags: deleteafterinstall; Check: not WebView2Installed

[Icons]
Name: "{group}\OpenPreamp"; Filename: "{app}\OpenPreamp.exe"
Name: "{autodesktop}\OpenPreamp"; Filename: "{app}\OpenPreamp.exe"; Tasks: desktopicon

[Run]
Filename: "{tmp}\MicrosoftEdgeWebview2Setup.exe"; Parameters: "/silent /install"; StatusMsg: "Installing the Microsoft Edge WebView2 Runtime..."; Check: not WebView2Installed
Filename: "{app}\OpenPreamp.exe"; Description: "{cm:LaunchProgram,OpenPreamp}"; Flags: nowait postinstall skipifsilent
; A self-update runs this installer with /SILENT /UPDATE=1 (desktop/scripts/appcast.py): reopen the app it closed.
Filename: "{app}\OpenPreamp.exe"; Flags: nowait; Check: IsSelfUpdate

[Code]
// The WebView2 runtime is there when either registration has a version above 0.0.0.0 (Microsoft's
// distribution docs): per-machine (32-bit registry view on 64-bit Windows), or per-user.
function WebView2Version(const Root: Integer; const Key: String): Boolean;
var
  V: String;
begin
  Result := RegQueryStringValue(Root, Key, 'pv', V) and (V <> '') and (V <> '0.0.0.0');
end;

function WebView2Installed: Boolean;
begin
  Result := WebView2Version(HKLM32, 'SOFTWARE\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}')
         or WebView2Version(HKCU, 'Software\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}');
end;

function IsSelfUpdate: Boolean;
begin
  Result := WizardSilent and (ExpandConstant('{param:UPDATE|0}') = '1');
end;
