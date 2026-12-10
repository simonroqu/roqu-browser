; personal: Registers Roqu as a browser, the way Windows lists browsers to choose the default from (Settings > Apps >
; Default apps). Windows lets only the user make it the default, so the installer only offers it. HKA is the current
; user's hive for an install for that user, and the machine's for an install for everyone. The names and the icons
; without quotes are as Chromium and Firefox register theirs.

#define BrowserExe "{app}\" + DirectoryOfExecutables + "\ladybird.exe"
#define BrowserKey "Software\Clients\StartMenuInternet\RoquBrowser"

[Registry]
; The page that the links and files open in. The Application key names the browser in Windows' lists of apps.
Root: HKA; Subkey: "Software\Classes\RoquBrowserURL"; ValueType: string; ValueName: ""; ValueData: "Roqu Browser URL"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\RoquBrowserURL"; ValueType: string; ValueName: "URL Protocol"; ValueData: ""
Root: HKA; Subkey: "Software\Classes\RoquBrowserURL\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{#BrowserExe},0"
Root: HKA; Subkey: "Software\Classes\RoquBrowserURL\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{#BrowserExe}"" ""%1"""
Root: HKA; Subkey: "Software\Classes\RoquBrowserURL\Application"; ValueType: string; ValueName: "ApplicationName"; ValueData: "Roqu Browser"
Root: HKA; Subkey: "Software\Classes\RoquBrowserURL\Application"; ValueType: string; ValueName: "ApplicationIcon"; ValueData: "{#BrowserExe},0"
Root: HKA; Subkey: "Software\Classes\RoquBrowserURL\Application"; ValueType: string; ValueName: "ApplicationDescription"; ValueData: "Access the Internet"
Root: HKA; Subkey: "Software\Classes\RoquBrowserHTML"; ValueType: string; ValueName: ""; ValueData: "Roqu Browser HTML Document"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\RoquBrowserHTML\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{#BrowserExe},0"
Root: HKA; Subkey: "Software\Classes\RoquBrowserHTML\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{#BrowserExe}"" ""%1"""
Root: HKA; Subkey: "Software\Classes\RoquBrowserHTML\Application"; ValueType: string; ValueName: "ApplicationName"; ValueData: "Roqu Browser"
Root: HKA; Subkey: "Software\Classes\RoquBrowserHTML\Application"; ValueType: string; ValueName: "ApplicationIcon"; ValueData: "{#BrowserExe},0"
Root: HKA; Subkey: "Software\Classes\RoquBrowserHTML\Application"; ValueType: string; ValueName: "ApplicationDescription"; ValueData: "Access the Internet"

; The browser and what it can open.
Root: HKA; Subkey: "{#BrowserKey}"; ValueType: string; ValueName: ""; ValueData: "Roqu Browser"; Flags: uninsdeletekey
Root: HKA; Subkey: "{#BrowserKey}\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{#BrowserExe},0"
Root: HKA; Subkey: "{#BrowserKey}\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{#BrowserExe}"""
Root: HKA; Subkey: "{#BrowserKey}\Capabilities"; ValueType: string; ValueName: "ApplicationName"; ValueData: "Roqu Browser"
Root: HKA; Subkey: "{#BrowserKey}\Capabilities"; ValueType: string; ValueName: "ApplicationDescription"; ValueData: "Browse the web with Roqu Browser"
Root: HKA; Subkey: "{#BrowserKey}\Capabilities"; ValueType: string; ValueName: "ApplicationIcon"; ValueData: "{#BrowserExe},0"
Root: HKA; Subkey: "{#BrowserKey}\Capabilities\StartMenu"; ValueType: string; ValueName: "StartMenuInternet"; ValueData: "RoquBrowser"
Root: HKA; Subkey: "{#BrowserKey}\Capabilities\URLAssociations"; ValueType: string; ValueName: "http"; ValueData: "RoquBrowserURL"
Root: HKA; Subkey: "{#BrowserKey}\Capabilities\URLAssociations"; ValueType: string; ValueName: "https"; ValueData: "RoquBrowserURL"
Root: HKA; Subkey: "{#BrowserKey}\Capabilities\FileAssociations"; ValueType: string; ValueName: ".htm"; ValueData: "RoquBrowserHTML"
Root: HKA; Subkey: "{#BrowserKey}\Capabilities\FileAssociations"; ValueType: string; ValueName: ".html"; ValueData: "RoquBrowserHTML"
Root: HKA; Subkey: "{#BrowserKey}\Capabilities\FileAssociations"; ValueType: string; ValueName: ".xhtml"; ValueData: "RoquBrowserHTML"
Root: HKA; Subkey: "{#BrowserKey}\Capabilities\FileAssociations"; ValueType: string; ValueName: ".svg"; ValueData: "RoquBrowserHTML"
Root: HKA; Subkey: "{#BrowserKey}\Capabilities\FileAssociations"; ValueType: string; ValueName: ".pdf"; ValueData: "RoquBrowserHTML"
; The name Windows knows the browser by, which ms-settings:defaultapps?registeredAppUser= takes. Earlier installs
; named it with a space.
Root: HKA; Subkey: "Software\RegisteredApplications"; ValueType: none; ValueName: "Roqu Browser"; Flags: deletevalue
Root: HKA; Subkey: "Software\RegisteredApplications"; ValueType: string; ValueName: "RoquBrowser"; ValueData: "{#BrowserKey}\Capabilities"; Flags: uninsdeletevalue

; "Open with" lists the browser for these files as well.
Root: HKA; Subkey: "Software\Classes\.htm\OpenWithProgids"; ValueType: none; ValueName: "RoquBrowserHTML"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.html\OpenWithProgids"; ValueType: none; ValueName: "RoquBrowserHTML"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.xhtml\OpenWithProgids"; ValueType: none; ValueName: "RoquBrowserHTML"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.svg\OpenWithProgids"; ValueType: none; ValueName: "RoquBrowserHTML"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.pdf\OpenWithProgids"; ValueType: none; ValueName: "RoquBrowserHTML"; Flags: uninsdeletevalue

[Code]
// Windows reads the list of browsers again once told that the associations changed.
procedure SHChangeNotify(wEventId: Integer; uFlags: Cardinal; dwItem1, dwItem2: Cardinal);
  external 'SHChangeNotify@shell32.dll stdcall';

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    SHChangeNotify($08000000, 0, 0, 0);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
    SHChangeNotify($08000000, 0, 0, 0);
end;
