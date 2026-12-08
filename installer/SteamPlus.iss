; ------------------------------------------------------------------------------
; Installateur Officiel Windows de SteamPlus — SEEWORLD Edition (Inno Setup 6+)
; Produit : SteamPlus-Setup-<version>.exe
; ------------------------------------------------------------------------------

#ifndef AppVersion
  #define AppVersion "0.8.0"
#endif
#ifndef AppVersionNumeric
  #define AppVersionNumeric "0.8.0.0"
#endif
#ifndef BuildDir
  #define BuildDir "..\build\Release"
#endif

#define AppUrl "https://github.com/TakDai/SteamPlus"

[Setup]
AppId={{8E3A91F2-5C4B-4A9E-B2D7-9284C17E5F10}
AppName=SteamPlus
AppVersion={#AppVersion}
AppVerName=SteamPlus {#AppVersion} (SEEWORLD Edition)
AppPublisher=SEEWORLD
AppPublisherURL={#AppUrl}
AppSupportURL={#AppUrl}/issues
AppUpdatesURL={#AppUrl}/releases
AppCopyright=SEEWORLD
VersionInfoVersion={#AppVersionNumeric}
VersionInfoDescription=Installateur Officiel SteamPlus (SEEWORLD Edition)
DefaultDirName={autopf}\SteamPlus
DefaultGroupName=SteamPlus
DisableProgramGroupPage=yes
DisableWelcomePage=no
OutputDir=..\dist
OutputBaseFilename=SteamPlus-Setup-{#AppVersion}
SetupIconFile=steamplus.ico
WizardImageFile=wizard.bmp
WizardSmallImageFile=wizard-small.bmp
UninstallDisplayIcon={app}\SteamVault.exe
UninstallDisplayName=SteamPlus (SEEWORLD Edition)
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
WizardSizePercent=110
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
CloseApplications=yes
RestartApplications=no
ShowLanguageDialog=auto

[Languages]
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
fr.TaskDesktop=Créer un raccourci SteamPlus sur le Bureau
en.TaskDesktop=Create a SteamPlus desktop shortcut
fr.TaskStartup=Lancer SteamPlus au démarrage de Windows
en.TaskStartup=Launch SteamPlus when Windows starts
fr.LaunchNow=Lancer SteamPlus maintenant
en.LaunchNow=Launch SteamPlus now

[Tasks]
Name: "desktopicon"; Description: "{cm:TaskDesktop}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "startupicon"; Description: "{cm:TaskStartup}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#BuildDir}\SteamVault.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildDir}\steamvault-idler.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildDir}\*.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\SteamPlus"; Filename: "{app}\SteamVault.exe"; WorkingDir: "{userappdata}\SteamPlus"
Name: "{autodesktop}\SteamPlus"; Filename: "{app}\SteamVault.exe"; WorkingDir: "{userappdata}\SteamPlus"; Tasks: desktopicon
Name: "{userstartup}\SteamPlus"; Filename: "{app}\SteamVault.exe"; WorkingDir: "{userappdata}\SteamPlus"; Tasks: startupicon

[Dirs]
Name: "{userappdata}\SteamPlus"

[Run]
Filename: "{app}\SteamVault.exe"; WorkingDir: "{userappdata}\SteamPlus"; Description: "{cm:LaunchNow}"; Flags: nowait postinstall skipifsilent
