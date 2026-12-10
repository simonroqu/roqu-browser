[Run]
; Comes first: the script included before ends in its [Code] section, where these comments would be code.
; personal: The browser runs the installer of a newer release with /UPDATE as it restarts (LibWebView/SelfUpdate.cpp). The
; installer then waits for the browser to end, installs over it, and starts it again, which reopens its windows and tabs.

; The mutex that the browser holds while it runs, which is also the installer's AppMutex
; (CPACK_LADYBIRD_MUTEX_HELD_WHILE_RUNNING).
#define BrowserMutex "org.ladybird.Ladybird.Running"

Filename: "{app}\{#DirectoryOfExecutables}\ladybird.exe"; Flags: nowait runasoriginaluser; Check: IsUpdate

[Code]
function IsUpdate: Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 1 to ParamCount do
    if CompareText(ParamStr(I), '/UPDATE') = 0 then
      Result := True;
end;

// The browser holds this mutex while it runs (AppMutex of the installer); it ends a moment after it starts us.
function WaitForBrowserToEnd: Boolean;
var
  Waited: Integer;
begin
  Waited := 0;
  while CheckForMutexes('{#BrowserMutex}') and (Waited < 60000) do
  begin
    Sleep(250);
    Waited := Waited + 250;
  end;
  Result := not CheckForMutexes('{#BrowserMutex}');
end;

<event('InitializeSetup')>
function WaitForBrowserWhenUpdating: Boolean;
begin
  Result := True;
  if IsUpdate then
    Result := WaitForBrowserToEnd;
end;
