{
   Double Commander
   -------------------------------------------------------------------------
   WFX plugin for working with rclone remotes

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

unit uRcloneUtil;

{$mode delphi}{$H+}

interface

uses
  SysUtils, WfxPlugin;

{ Path parsing functions }
function ExtractRemoteName(const Path: UnicodeString): UnicodeString;
function ExtractRemotePath(const Path: UnicodeString): UnicodeString;
function BuildRclonePath(const RemoteName, RemotePath: UnicodeString): UnicodeString;
function IsRootPath(const Path: UnicodeString): Boolean;

{ String conversion utilities }
function WideToUTF8(const S: UnicodeString): RawByteString;
function UTF8ToWide(const S: RawByteString): UnicodeString;
function StrToFileTime(const ISOTime: AnsiString): TFileTime;

{ File attribute helpers }
function UnixModeToAttributes(Mode: LongWord; IsDir: Boolean): DWORD;

implementation

uses
  DateUtils;

function ExtractRemoteName(const Path: UnicodeString): UnicodeString;
var
  I: Integer;
  WorkPath: UnicodeString;
begin
  Result := '';
  WorkPath := Path;

  // Remove leading slash
  if (Length(WorkPath) > 0) and (WorkPath[1] = '/') then
    Delete(WorkPath, 1, 1);
  if (Length(WorkPath) > 0) and (WorkPath[1] = '\') then
    Delete(WorkPath, 1, 1);

  // Find first path separator
  I := Pos('/', WorkPath);
  if I = 0 then
    I := Pos('\', WorkPath);

  if I > 0 then
    Result := Copy(WorkPath, 1, I - 1)
  else
    Result := WorkPath;
end;

function ExtractRemotePath(const Path: UnicodeString): UnicodeString;
var
  I: Integer;
  WorkPath: UnicodeString;
begin
  Result := '';
  WorkPath := Path;

  // Remove leading slash
  if (Length(WorkPath) > 0) and (WorkPath[1] = '/') then
    Delete(WorkPath, 1, 1);
  if (Length(WorkPath) > 0) and (WorkPath[1] = '\') then
    Delete(WorkPath, 1, 1);

  // Find first path separator (after remote name)
  I := Pos('/', WorkPath);
  if I = 0 then
    I := Pos('\', WorkPath);

  if I > 0 then
    Result := Copy(WorkPath, I + 1, MaxInt)
  else
    Result := '';

  // Convert backslashes to forward slashes for rclone. Done in place rather than with
  // StringReplace, which has no UnicodeString overload and would round-trip the path
  // through the system code page.
  for I := 1 to Length(Result) do
    if Result[I] = '\' then
      Result[I] := '/';
end;

function BuildRclonePath(const RemoteName, RemotePath: UnicodeString): UnicodeString;
begin
  if RemotePath = '' then
    Result := RemoteName + ':'
  else
    Result := RemoteName + ':' + RemotePath;
end;

function IsRootPath(const Path: UnicodeString): Boolean;
begin
  Result := (Path = '/') or (Path = '\') or (Path = '');
end;

{ Convert UTF-16 to UTF-8 bytes.

  Uses the System unit primitives rather than UTF8Encode/UTF8Decode on purpose: those
  go through the widestring manager, which without cwstring maps every code point above
  U+007F to '?'. RawByteString (CP_NONE) keeps the compiler from inserting an implicit
  code page conversion at the call sites. }
function WideToUTF8(const S: UnicodeString): RawByteString;
var
  Len: SizeUInt;
begin
  Result := '';
  if S = '' then Exit;
  // Worst case is 3 bytes per UTF-16 code unit, plus the terminating #0
  SetLength(Result, Length(S) * 3 + 1);
  Len := System.UnicodeToUtf8(PAnsiChar(Result), Length(Result), PUnicodeChar(S), Length(S));
  if Len > 1 then
    SetLength(Result, Len - 1)  // Len counts the terminating #0
  else
    Result := '';
end;

{ Convert UTF-8 bytes to UTF-16. See the note on WideToUTF8. }
function UTF8ToWide(const S: RawByteString): UnicodeString;
var
  Len: SizeUInt;
begin
  Result := '';
  if S = '' then Exit;
  // UTF-8 never expands: at most one UTF-16 code unit per byte, plus the terminating #0
  SetLength(Result, Length(S) + 1);
  Len := System.Utf8ToUnicode(PUnicodeChar(Result), Length(Result), PAnsiChar(S), Length(S));
  if Len > 1 then
    SetLength(Result, Len - 1)  // Len counts the terminating #0
  else
    Result := '';
end;

function StrToFileTime(const ISOTime: AnsiString): TFileTime;
var
  Year, Month, Day, Hour, Min, Sec: Integer;
  MilliSec: Integer;
  I, Len, FracDigits: Integer;
  TzSign, TzHour, TzMin, TzOffsetMinutes: Integer;
  DT: TDateTime;
  Ticks: Int64;
  DaysSince1899: Int64;
  MsInDay: Int64;
begin
  Result.dwLowDateTime := $FFFFFFFE;
  Result.dwHighDateTime := $FFFFFFFF;

  Len := Length(ISOTime);
  if Len < 19 then
    Exit;

  try
    // Parse ISO 8601 date/time: YYYY-MM-DDTHH:MM:SS[.fffffffff][Z|±HH:MM|±HHMM]
    Year := StrToIntDef(Copy(ISOTime, 1, 4), 0);
    Month := StrToIntDef(Copy(ISOTime, 6, 2), 0);
    Day := StrToIntDef(Copy(ISOTime, 9, 2), 0);
    Hour := StrToIntDef(Copy(ISOTime, 12, 2), -1);
    Min := StrToIntDef(Copy(ISOTime, 15, 2), -1);
    Sec := StrToIntDef(Copy(ISOTime, 18, 2), -1);

    if (Year = 0) or (Month = 0) or (Day = 0) or (Hour < 0) or (Min < 0) or (Sec < 0) then
      Exit;

    // Parse variable-length fractional seconds into milliseconds
    MilliSec := 0;
    I := 20;
    if (I <= Len) and ((ISOTime[I] = '.') or (ISOTime[I] = ',')) then
    begin
      Inc(I);
      FracDigits := 0;
      while (I <= Len) and (ISOTime[I] in ['0'..'9']) do
      begin
        if FracDigits < 3 then
        begin
          MilliSec := MilliSec * 10 + (Ord(ISOTime[I]) - Ord('0'));
          Inc(FracDigits);
        end;
        Inc(I);
      end;
      while FracDigits < 3 do
      begin
        MilliSec := MilliSec * 10;
        Inc(FracDigits);
      end;
    end;

    // Parse optional timezone offset (Z, +HH:MM, -HH:MM, +HHMM, -HHMM)
    TzOffsetMinutes := 0;
    if (I <= Len) and ((ISOTime[I] = '+') or (ISOTime[I] = '-')) then
    begin
      if ISOTime[I] = '+' then TzSign := 1 else TzSign := -1;
      Inc(I);
      if I + 1 <= Len then
      begin
        TzHour := StrToIntDef(Copy(ISOTime, I, 2), 0);
        Inc(I, 2);
        if (I <= Len) and (ISOTime[I] = ':') then
          Inc(I);
        if I + 1 <= Len then
          TzMin := StrToIntDef(Copy(ISOTime, I, 2), 0)
        else
          TzMin := 0;
        TzOffsetMinutes := TzSign * (TzHour * 60 + TzMin);
      end;
    end;

    // EncodeDateTime validates calendar ranges; subtract timezone offset to convert to UTC
    DT := EncodeDateTime(Year, Month, Day, Hour, Min, Sec, 0);
    if TzOffsetMinutes <> 0 then
      DT := DT - (TzOffsetMinutes / 1440.0);

    // Convert to Windows FILETIME (100-nanosecond intervals since Jan 1, 1601)
    // TDateTime is days since Dec 30, 1899; difference between 1601-01-01 and 1899-12-30 is 109205 days.
    DaysSince1899 := Trunc(DT);
    MsInDay := Round(Frac(DT) * 86400000.0) + MilliSec;
    Ticks := (DaysSince1899 + 109205) * Int64(864000000000) + MsInDay * Int64(10000);

    Result.dwLowDateTime := DWORD(Ticks);
    Result.dwHighDateTime := DWORD(Ticks shr 32);
  except
    // Return invalid time on parse error
  end;
end;

function UnixModeToAttributes(Mode: LongWord; IsDir: Boolean): DWORD;
begin
  if IsDir then
    Result := FILE_ATTRIBUTE_DIRECTORY
  else
    Result := FILE_ATTRIBUTE_NORMAL;

  // Store Unix mode in high bits
  Result := Result or FILE_ATTRIBUTE_UNIX_MODE or (Mode shl 16);
end;

end.
