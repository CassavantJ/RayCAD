; RayCAD per-user installer (Inno Setup 6). Built by .github/workflows/package.yml on the GitHub Windows runner,
; whose image has Inno Setup; this development PC has no installer tool, so the installer is not built locally.
;
;   ISCC.exe /DAppVersion=0.1.0 /DSourceDir=<staged folder> /DOutputDir=<dist> packaging\windows\raycad.iss
;
; <staged folder> is what packaging/windows/stage.py made: the same files as the portable zip. The installer asks
; for no administrator rights: it installs for the current user only, to %LOCALAPPDATA%\Programs\RayCAD by
; default, with a Start menu entry and an uninstaller (Settings, Apps; or the Start menu), and writes only under
; HKEY_CURRENT_USER. Qt and OpenCASCADE are installed as the DLLs they are, so they stay replaceable.

#ifndef AppVersion
  #error Pass /DAppVersion=<x.y.z>
#endif
#ifndef SourceDir
  #error Pass /DSourceDir=<the folder stage.py staged>
#endif
#ifndef OutputDir
  #define OutputDir "."
#endif

[Setup]
; A fixed AppId: an upgrade or reinstall finds the earlier installation. Never change it.
AppId={{6E3C9B47-2A1D-4F5E-9C8B-0D7A1F3E5B92}
AppName=RayCAD
AppVersion={#AppVersion}
AppVerName=RayCAD {#AppVersion}
AppPublisher=RayCAD project
AppPublisherURL=https://github.com/CassavantJ/RayCAD
AppSupportURL=https://github.com/CassavantJ/RayCAD/issues
AppUpdatesURL=https://github.com/CassavantJ/RayCAD/releases
AppCopyright=RayCAD project, LGPL-2.1-or-later
VersionInfoVersion={#AppVersion}
VersionInfoCompany=RayCAD project
VersionInfoProductName=RayCAD
VersionInfoDescription=RayCAD installer
; Per user, no administrator rights; the user may not switch to an all-users install.
PrivilegesRequired=lowest
DefaultDirName={autopf}\RayCAD
DefaultGroupName=RayCAD
DisableProgramGroupPage=yes
UsePreviousAppDir=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 10 version 1809 or later, the oldest Windows 10 that Qt 6 supports (PLAN.md: Windows 10 22H2 and 11).
MinVersion=10.0.17763
LicenseFile={#SourceDir}\licenses\RayCAD-LICENSE.txt
InfoBeforeFile={#SourceDir}\NOTICE.txt
OutputDir={#OutputDir}
OutputBaseFilename=RayCAD-{#AppVersion}-win64-setup
UninstallDisplayName=RayCAD {#AppVersion}
UninstallDisplayIcon={app}\raycad.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; Every installed file gets this time stamp (the files' own times otherwise), for a repeatable installer.
TimeStampsInUTC=yes
TouchDate=2000-01-01
TouchTime=00:00:00
CloseApplications=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs touch

[Icons]
Name: "{autoprograms}\RayCAD"; Filename: "{app}\raycad.exe"
Name: "{autodesktop}\RayCAD"; Filename: "{app}\raycad.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\raycad.exe"; Description: "{cm:LaunchProgram,RayCAD}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; Only the program folder. Documents, the user library and settings live elsewhere and are kept.
Type: dirifempty; Name: "{app}"
