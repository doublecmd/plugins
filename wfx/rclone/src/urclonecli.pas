{
   Double Commander
   -------------------------------------------------------------------------
   WFX plugin for working with rclone remotes - CLI wrapper

   Copyright (C) 2026 Miklos Mukka Szel <hello@miklos-szel.com>

   This library is free software; you can redistribute it and/or
   modify it under the terms of the GNU Lesser General Public
   License as published by the Free Software Foundation; either
   version 2.1 of the License, or (at your option) any later version.

   This library is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Lesser General Public License for more details.

   You should have received a copy of the GNU Lesser General Public
   License along with this library; if not, write to the Free Software
   Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301 USA
}

unit uRcloneCli;

{$mode delphi}{$H+}

interface

uses
  Classes, SysUtils, Process, Pipes, WfxPlugin, uRcloneJson;

type
  TProgressCallback = function(SourceName, TargetName: PWideChar;
    PercentDone: Integer): Integer;

  TRcloneCli = class
  private
    FRclonePath: AnsiString;
    FConfigPath: AnsiString;
    FProgressProc: TProgressCallback;
    FPluginNr: Integer;
    procedure ConfigureProcess(AProcess: TProcess; const Args: array of RawByteString);
    function RunCommand(const Args: array of RawByteString; out Output: RawByteString;
      out ErrorOutput: RawByteString; out ExitCode: Integer): Boolean;
    function RunCommandWithProgress(const Args: array of RawByteString;
      const SourceName, TargetName: UnicodeString;
      out ErrorOutput: RawByteString; out ExitCode: Integer): Boolean;
    function ParseProgressPercentage(const Line: AnsiString): Integer;
  public
    constructor Create;
    destructor Destroy; override;

    { Initialize with callback functions }
    procedure Initialize(PluginNr: Integer; ProgressProc: TProgressCallback);

    { List all configured remotes. Returns nil if rclone failed; an empty list
      means rclone succeeded and there are no remotes. ErrorOutput has the details. }
    function ListRemotes(out ErrorOutput: RawByteString): TStringList;

    { List directory contents. Returns nil if rclone failed; an empty list means
      rclone succeeded and the directory is empty. ErrorOutput has the details. }
    function ListDirectory(const RemotePath: RawByteString;
      out ErrorOutput: RawByteString): TRcloneFileList;

    { File operations }
    function CopyToLocal(const RemotePath, LocalPath: RawByteString;
      out ErrorOutput: RawByteString): Integer;
    function CopyToRemote(const LocalPath, RemotePath: RawByteString;
      out ErrorOutput: RawByteString): Integer;
    function CopyRemoteFile(const SrcPath, DstPath: RawByteString;
      OverWrite: Boolean; out ErrorOutput: RawByteString): Integer;
    function MoveRemoteFile(const OldPath, NewPath: RawByteString;
      OverWrite: Boolean; out ErrorOutput: RawByteString): Integer;
    function DeleteFile(const RemotePath: RawByteString;
      out ErrorOutput: RawByteString): Boolean;
    function DeleteDir(const RemotePath: RawByteString;
      out ErrorOutput: RawByteString): Boolean;
    function MakeDir(const RemotePath: RawByteString;
      out ErrorOutput: RawByteString): Boolean;

    property RclonePath: AnsiString read FRclonePath write FRclonePath;
  end;

{ Map rclone exit codes to WFX results }
function RcloneExitToWfx(ExitCode: Integer; const ErrorOutput: RawByteString): Integer;

implementation

uses
  uRcloneUtil;

const
  // Common rclone installation paths on different platforms
  RCLONE_SEARCH_PATHS: array[0..7] of AnsiString = (
    '/usr/local/bin/rclone',        // Homebrew on Intel Mac, manual install
    '/opt/homebrew/bin/rclone',     // Homebrew on Apple Silicon
    '/usr/bin/rclone',              // System package managers
    '/snap/bin/rclone',             // Snap on Linux
    '/home/linuxbrew/.linuxbrew/bin/rclone', // Linuxbrew
    'C:\Program Files\rclone\rclone.exe',    // Windows
    'C:\rclone\rclone.exe',         // Windows alternative
    'rclone'                        // Fallback to PATH
  );

function FindRclonePath: AnsiString;
var
  I: Integer;
  PathEnv, Found: AnsiString;
begin
  // Prefer PATH first (honors user's custom/brew/scoop/winget installation)
  PathEnv := GetEnvironmentVariable('PATH');
  if PathEnv <> '' then
  begin
    {$IFDEF MSWINDOWS}
    Found := ExeSearch('rclone.exe', PathEnv);
    {$ELSE}
    Found := ExeSearch('rclone', PathEnv);
    {$ENDIF}
    if Found <> '' then
    begin
      Result := Found;
      Exit;
    end;
  end;

  // Search common paths (e.g. GUI apps on macOS with minimal PATH)
  for I := Low(RCLONE_SEARCH_PATHS) to High(RCLONE_SEARCH_PATHS) - 1 do
  begin
    if FileExists(RCLONE_SEARCH_PATHS[I]) then
    begin
      Result := RCLONE_SEARCH_PATHS[I];
      Exit;
    end;
  end;

  // Fallback to just 'rclone'
  Result := 'rclone';
end;

function GetHomeDir: AnsiString;
begin
  {$IFDEF MSWINDOWS}
  Result := GetEnvironmentVariable('USERPROFILE');
  if Result = '' then
    Result := GetEnvironmentVariable('HOME');
  {$ELSE}
  Result := GetEnvironmentVariable('HOME');
  if Result = '' then
    Result := ExpandFileName('~');
  {$ENDIF}
end;

function FindRcloneConfigPath: AnsiString;
var
  ConfigDir: AnsiString;
begin
  // Honor explicit RCLONE_CONFIG first
  Result := GetEnvironmentVariable('RCLONE_CONFIG');
  if (Result <> '') and FileExists(Result) then Exit;

  {$IFDEF MSWINDOWS}
  ConfigDir := GetEnvironmentVariable('APPDATA');
  if ConfigDir <> '' then
  begin
    Result := IncludeTrailingPathDelimiter(ConfigDir) + 'rclone\rclone.conf';
    if FileExists(Result) then Exit;
  end;

  ConfigDir := GetHomeDir;
  if ConfigDir <> '' then
  begin
    Result := IncludeTrailingPathDelimiter(ConfigDir) + '.config\rclone\rclone.conf';
    if FileExists(Result) then Exit;

    Result := IncludeTrailingPathDelimiter(ConfigDir) + '.rclone.conf';
    if FileExists(Result) then Exit;
  end;
  {$ELSE}
  // Check XDG config first
  ConfigDir := GetEnvironmentVariable('XDG_CONFIG_HOME');
  if ConfigDir <> '' then
  begin
    Result := IncludeTrailingPathDelimiter(ConfigDir) + 'rclone/rclone.conf';
    if FileExists(Result) then Exit;
  end;

  // Check ~/.config/rclone/rclone.conf
  ConfigDir := GetHomeDir;
  if ConfigDir <> '' then
  begin
    Result := IncludeTrailingPathDelimiter(ConfigDir) + '.config/rclone/rclone.conf';
    if FileExists(Result) then Exit;

    // Check ~/.rclone.conf (old location)
    Result := IncludeTrailingPathDelimiter(ConfigDir) + '.rclone.conf';
    if FileExists(Result) then Exit;
  end;
  {$ENDIF}

  // Let rclone resolve its own default if none of the known paths exist
  Result := '';
end;

constructor TRcloneCli.Create;
begin
  inherited Create;
  FRclonePath := FindRclonePath;
  FConfigPath := FindRcloneConfigPath;
  FProgressProc := nil;
  FPluginNr := 0;
end;

destructor TRcloneCli.Destroy;
begin
  inherited Destroy;
end;

procedure TRcloneCli.Initialize(PluginNr: Integer; ProgressProc: TProgressCallback);
begin
  FPluginNr := PluginNr;
  FProgressProc := ProgressProc;
end;

procedure TRcloneCli.ConfigureProcess(AProcess: TProcess; const Args: array of RawByteString);
var
  I, EnvCount: Integer;
  EnvEntry: AnsiString;
  HasPath, HasHome: Boolean;
  {$IFNDEF MSWINDOWS}
  PathVal: AnsiString;
  {$ENDIF}
begin
  AProcess.Executable := FRclonePath;

  if FConfigPath <> '' then
  begin
    AProcess.Parameters.Add('--config');
    AProcess.Parameters.Add(FConfigPath);
  end;

  for I := Low(Args) to High(Args) do
    AProcess.Parameters.Add(Args[I]);

  // Preserve parent environment (SSH_AUTH_SOCK, RCLONE_CONFIG*, proxies, APPDATA, etc.)
  HasPath := False;
  HasHome := False;
  EnvCount := GetEnvironmentVariableCount;
  for I := 1 to EnvCount do
  begin
    EnvEntry := GetEnvironmentString(I);
    {$IFDEF MSWINDOWS}
    if Pos('PATH=', UpperCase(Copy(EnvEntry, 1, 5))) = 1 then
      HasPath := True;
    {$ELSE}
    if Pos('PATH=', EnvEntry) = 1 then
    begin
      HasPath := True;
      PathVal := Copy(EnvEntry, 6, MaxInt);
      if Pos('/opt/homebrew/bin', PathVal) = 0 then
        PathVal := PathVal + ':/opt/homebrew/bin';
      if Pos('/usr/local/bin', PathVal) = 0 then
        PathVal := PathVal + ':/usr/local/bin';
      EnvEntry := 'PATH=' + PathVal;
    end
    else if Pos('HOME=', EnvEntry) = 1 then
      HasHome := True;
    {$ENDIF}
    AProcess.Environment.Add(EnvEntry);
  end;

  {$IFNDEF MSWINDOWS}
  if not HasPath then
    AProcess.Environment.Add('PATH=/usr/local/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin');
  if not HasHome then
    AProcess.Environment.Add('HOME=' + GetHomeDir);
  {$ENDIF}
end;

{ Read everything currently buffered in a pipe without blocking.
  Returns the number of bytes appended to AStream. }
function DrainPipe(APipe: TInputPipeStream; AStream: TStream): Integer;
var
  Buffer: array[0..8191] of Byte;
  Avail, BytesRead: Integer;
begin
  Result := 0;
  if APipe = nil then Exit;
  repeat
    Avail := APipe.NumBytesAvailable;
    if Avail <= 0 then Break;
    if Avail > SizeOf(Buffer) then
      Avail := SizeOf(Buffer);
    BytesRead := APipe.Read(Buffer, Avail);
    if BytesRead <= 0 then Break;
    AStream.Write(Buffer, BytesRead);
    Inc(Result, BytesRead);
  until False;
end;

{ Materialize a stream's bytes verbatim. Deliberately not TStringStream.DataString,
  which decodes and re-encodes through TEncoding.Default and would corrupt UTF-8 file
  names whenever the system code page is not UTF-8. }
function StreamToRawBytes(AStream: TMemoryStream): RawByteString;
begin
  if AStream.Size = 0 then
    Result := ''
  else
    SetString(Result, PAnsiChar(AStream.Memory), AStream.Size);
end;

function TRcloneCli.RunCommand(const Args: array of RawByteString;
  out Output: RawByteString; out ErrorOutput: RawByteString; out ExitCode: Integer): Boolean;
var
  AProcess: TProcess;
  OutputStream, ErrorStream: TMemoryStream;
  SleepMs: Integer;
begin
  Result := False;
  Output := '';
  ErrorOutput := '';
  ExitCode := -1;

  AProcess := TProcess.Create(nil);
  OutputStream := TMemoryStream.Create;
  ErrorStream := TMemoryStream.Create;
  try
    ConfigureProcess(AProcess, Args);

    // Keep stderr separate: rclone writes log messages (e.g. the SFTP
    // "No host key validation is being performed" NOTICE) to stderr, and
    // merging them into stdout would corrupt the JSON of lsjson & friends.
    AProcess.Options := [poUsePipes, poNoConsole];

    try
      AProcess.Execute;

      // Drain both pipes until the process is gone and nothing is left
      SleepMs := 1;
      repeat
        if DrainPipe(AProcess.Output, OutputStream) +
           DrainPipe(AProcess.Stderr, ErrorStream) = 0 then
        begin
          if not AProcess.Running then Break;
          Sleep(SleepMs);
          if SleepMs < 10 then
            SleepMs := SleepMs * 2;
        end
        else
          SleepMs := 1;
      until False;

      ExitCode := AProcess.ExitCode;
      Output := StreamToRawBytes(OutputStream);
      ErrorOutput := StreamToRawBytes(ErrorStream);
      Result := True;
    except
      on E: Exception do
      begin
        ErrorOutput := E.Message;
        Result := False;
      end;
    end;
  finally
    ErrorStream.Free;
    OutputStream.Free;
    AProcess.Free;
  end;
end;

function TRcloneCli.ParseProgressPercentage(const Line: AnsiString): Integer;
var
  PctPos: Integer;
  PctStr: AnsiString;
  I: Integer;
begin
  Result := -1;

  // Look for percentage in rclone progress output
  // Format: "Transferred: ... 42%, ..."
  PctPos := Pos('%', Line);
  if PctPos > 0 then
  begin
    // Walk backwards to find the start of the number
    I := PctPos - 1;
    while (I > 0) and (Line[I] in ['0'..'9']) do
      Dec(I);

    if I < PctPos - 1 then
    begin
      PctStr := Copy(Line, I + 1, PctPos - I - 1);
      Result := StrToIntDef(PctStr, -1);
      if Result > 100 then
        Result := 100;
    end;
  end;
end;

function TRcloneCli.RunCommandWithProgress(const Args: array of RawByteString;
  const SourceName, TargetName: UnicodeString;
  out ErrorOutput: RawByteString; out ExitCode: Integer): Boolean;
const
  MAX_TAIL_BYTES = 4096;
var
  AProcess: TProcess;
  Avail, BytesRead, SepPos, Pct, LatestPct, LastReportedPct, IdleMs: Integer;
  Buffer: array[0..4095] of Byte;
  Chunk, LineBuf, Line, TailBuf: RawByteString;
  UserAbort: Boolean;
  WSource, WTarget: UnicodeString;

  function FindLineBreak(const S: RawByteString): Integer;
  var
    K: Integer;
  begin
    for K := 1 to Length(S) do
      if (S[K] = #10) or (S[K] = #13) then
      begin
        Result := K;
        Exit;
      end;
    Result := 0;
  end;

  procedure AppendTail(const S: RawByteString);
  begin
    TailBuf := TailBuf + S;
    if Length(TailBuf) > MAX_TAIL_BYTES then
      TailBuf := Copy(TailBuf, Length(TailBuf) - MAX_TAIL_BYTES + 1, MAX_TAIL_BYTES);
  end;

begin
  Result := False;
  ErrorOutput := '';
  ExitCode := -1;
  UserAbort := False;
  LastReportedPct := 0;
  LineBuf := '';
  TailBuf := '';

  WSource := SourceName;
  WTarget := TargetName;

  AProcess := TProcess.Create(nil);
  try
    ConfigureProcess(AProcess, Args);

    // Add progress flags (one-line stats avoids multi-line terminal redraws)
    AProcess.Parameters.Add('--progress');
    AProcess.Parameters.Add('--stats');
    AProcess.Parameters.Add('500ms');
    AProcess.Parameters.Add('--stats-one-line');

    AProcess.Options := [poUsePipes, poStderrToOutPut, poNoConsole];

    try
      AProcess.Execute;

      // Report initial progress
      if Assigned(FProgressProc) then
      begin
        if FProgressProc(PWideChar(WSource), PWideChar(WTarget), 0) <> 0 then
        begin
          AProcess.Terminate(1);
          UserAbort := True;
        end;
      end;

      IdleMs := 0;

      // Non-blocking drain + line-buffered progress parsing
      while not UserAbort do
      begin
        Avail := AProcess.Output.NumBytesAvailable;
        if Avail > 0 then
        begin
          if Avail > SizeOf(Buffer) then
            Avail := SizeOf(Buffer);
          BytesRead := AProcess.Output.Read(Buffer, Avail);
          if BytesRead > 0 then
          begin
            IdleMs := 0;
            SetString(Chunk, PAnsiChar(@Buffer[0]), BytesRead);
            AppendTail(Chunk);
            LineBuf := LineBuf + Chunk;

            LatestPct := -1;
            SepPos := FindLineBreak(LineBuf);
            while SepPos > 0 do
            begin
              Line := Copy(LineBuf, 1, SepPos - 1);
              Delete(LineBuf, 1, SepPos);
              if Line <> '' then
              begin
                Pct := ParseProgressPercentage(Line);
                if Pct >= 0 then
                  LatestPct := Pct;
              end;
              SepPos := FindLineBreak(LineBuf);
            end;

            if (LatestPct >= 0) and Assigned(FProgressProc) then
            begin
              LastReportedPct := LatestPct;
              if FProgressProc(PWideChar(WSource), PWideChar(WTarget), LatestPct) <> 0 then
              begin
                AProcess.Terminate(1);
                UserAbort := True;
              end;
            end;
          end;
        end
        else
        begin
          if not AProcess.Running then
            Break;
          Sleep(10);
          Inc(IdleMs, 10);
          // Poll callback periodically so user abort stays responsive during quiet periods
          if (IdleMs >= 200) and Assigned(FProgressProc) then
          begin
            IdleMs := 0;
            if FProgressProc(PWideChar(WSource), PWideChar(WTarget), LastReportedPct) <> 0 then
            begin
              AProcess.Terminate(1);
              UserAbort := True;
            end;
          end;
        end;
      end;

      if UserAbort then
      begin
        ExitCode := -2;  // Special code for user abort
        Result := True;
      end
      else
      begin
        ExitCode := AProcess.ExitCode;
        Result := True;
        if ExitCode = 0 then
        begin
          if Assigned(FProgressProc) then
            FProgressProc(PWideChar(WSource), PWideChar(WTarget), 100);
        end
        else
          ErrorOutput := Trim(TailBuf);
      end;

    except
      on E: Exception do
      begin
        ErrorOutput := E.Message;
        Result := False;
      end;
    end;
  finally
    AProcess.Free;
  end;
end;

function TRcloneCli.ListRemotes(out ErrorOutput: RawByteString): TStringList;
var
  Output: RawByteString;
  ExitCode: Integer;
begin
  Result := nil;
  if RunCommand(['listremotes'], Output, ErrorOutput, ExitCode) and (ExitCode = 0) then
    Result := ParseListRemotes(Output);
end;

function TRcloneCli.ListDirectory(const RemotePath: RawByteString;
  out ErrorOutput: RawByteString): TRcloneFileList;
var
  Output: RawByteString;
  ExitCode: Integer;
begin
  Result := nil;
  if RunCommand(['lsjson', '--no-mimetype', RemotePath], Output, ErrorOutput, ExitCode) and (ExitCode = 0) then
    Result := ParseLsJson(Output);
end;

function TRcloneCli.CopyToLocal(const RemotePath, LocalPath: RawByteString;
  out ErrorOutput: RawByteString): Integer;
var
  ExitCode: Integer;
begin
  if RunCommandWithProgress(['copyto', RemotePath, LocalPath],
    UTF8ToWide(RemotePath), UTF8ToWide(LocalPath), ErrorOutput, ExitCode) then
  begin
    if ExitCode = 0 then
      Result := FS_FILE_OK
    else if ExitCode = -2 then
      Result := FS_FILE_USERABORT
    else
      Result := RcloneExitToWfx(ExitCode, ErrorOutput);
  end
  else
    Result := FS_FILE_READERROR;
end;

function TRcloneCli.CopyToRemote(const LocalPath, RemotePath: RawByteString;
  out ErrorOutput: RawByteString): Integer;
var
  ExitCode: Integer;
begin
  if RunCommandWithProgress(['copyto', LocalPath, RemotePath],
    UTF8ToWide(LocalPath), UTF8ToWide(RemotePath), ErrorOutput, ExitCode) then
  begin
    if ExitCode = 0 then
      Result := FS_FILE_OK
    else if ExitCode = -2 then
      Result := FS_FILE_USERABORT
    else
      Result := RcloneExitToWfx(ExitCode, ErrorOutput);
  end
  else
    Result := FS_FILE_WRITEERROR;
end;

function TRcloneCli.CopyRemoteFile(const SrcPath, DstPath: RawByteString;
  OverWrite: Boolean; out ErrorOutput: RawByteString): Integer;
var
  ExitCode: Integer;
  Ok: Boolean;
begin
  if OverWrite then
    Ok := RunCommandWithProgress(['copyto', SrcPath, DstPath],
      UTF8ToWide(SrcPath), UTF8ToWide(DstPath), ErrorOutput, ExitCode)
  else
    Ok := RunCommandWithProgress(['copyto', '--ignore-existing', SrcPath, DstPath],
      UTF8ToWide(SrcPath), UTF8ToWide(DstPath), ErrorOutput, ExitCode);

  if Ok then
  begin
    if ExitCode = 0 then
      Result := FS_FILE_OK
    else if ExitCode = -2 then
      Result := FS_FILE_USERABORT
    else
      Result := RcloneExitToWfx(ExitCode, ErrorOutput);
  end
  else
    Result := FS_FILE_WRITEERROR;
end;

function TRcloneCli.MoveRemoteFile(const OldPath, NewPath: RawByteString;
  OverWrite: Boolean; out ErrorOutput: RawByteString): Integer;
var
  ExitCode: Integer;
  Ok: Boolean;
begin
  if OverWrite then
    Ok := RunCommandWithProgress(['moveto', OldPath, NewPath],
      UTF8ToWide(OldPath), UTF8ToWide(NewPath), ErrorOutput, ExitCode)
  else
    Ok := RunCommandWithProgress(['moveto', '--ignore-existing', OldPath, NewPath],
      UTF8ToWide(OldPath), UTF8ToWide(NewPath), ErrorOutput, ExitCode);

  if Ok then
  begin
    if ExitCode = 0 then
      Result := FS_FILE_OK
    else if ExitCode = -2 then
      Result := FS_FILE_USERABORT
    else
      Result := RcloneExitToWfx(ExitCode, ErrorOutput);
  end
  else
    Result := FS_FILE_WRITEERROR;
end;

function TRcloneCli.DeleteFile(const RemotePath: RawByteString;
  out ErrorOutput: RawByteString): Boolean;
var
  Output: RawByteString;
  ExitCode: Integer;
begin
  Result := RunCommand(['delete', RemotePath], Output, ErrorOutput, ExitCode) and (ExitCode = 0);
end;

function TRcloneCli.DeleteDir(const RemotePath: RawByteString;
  out ErrorOutput: RawByteString): Boolean;
var
  Output: RawByteString;
  ExitCode: Integer;
begin
  Result := RunCommand(['rmdir', RemotePath], Output, ErrorOutput, ExitCode) and (ExitCode = 0);
end;

function TRcloneCli.MakeDir(const RemotePath: RawByteString;
  out ErrorOutput: RawByteString): Boolean;
var
  Output: RawByteString;
  ExitCode: Integer;
begin
  Result := RunCommand(['mkdir', RemotePath], Output, ErrorOutput, ExitCode) and (ExitCode = 0);
end;

function RcloneExitToWfx(ExitCode: Integer; const ErrorOutput: RawByteString): Integer;
var
  LowerError: RawByteString;
begin
  case ExitCode of
    0: Result := FS_FILE_OK;
    3: Result := FS_FILE_NOTFOUND;  // directory not found
    4: Result := FS_FILE_NOTFOUND;  // file not found
  else
    begin
      LowerError := LowerCase(ErrorOutput);

      if Pos('permission denied', LowerError) > 0 then
        Result := FS_FILE_READERROR
      else if Pos('no space', LowerError) > 0 then
        Result := FS_FILE_WRITEERROR
      else if Pos('not found', LowerError) > 0 then
        Result := FS_FILE_NOTFOUND
      else if Pos('access denied', LowerError) > 0 then
        Result := FS_FILE_READERROR
      else
        Result := FS_FILE_READERROR;
    end;
  end;
end;

end.
