; Compile with Inno Setup 6 after the Windows ZIP has been staged in dist/package.
#define Payload "..\dist\package"

[Setup]
AppId=StimmverkVST3x64
AppName=STIMMVERK
AppVersion={#Version}
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
DefaultDirName={commoncf64}\VST3\STIMMVERK
DisableProgramGroupPage=yes
PrivilegesRequired=admin
UsePreviousTasks=no
SetupIconFile=Stimmverk.ico
WizardStyle=modern
Compression=lzma2
SolidCompression=yes
UninstallFilesDir={app}\uninstall
OutputDir=..\dist
OutputBaseFilename=Stimmverk-{#Version}-{#Revision}-Windows-x64-Setup

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "sc01"; Description: "Download and install SC-01 ROM (SV01)"; GroupDescription: "Optional voice data:"
Name: "ssi263a"; Description: "Download and install SSI-263A ROM (SV02)"; GroupDescription: "Optional voice data:"

[Files]
Source: "{#Payload}\Stimmverk.vst3\*"; DestDir: "{app}\Stimmverk.vst3"; Flags: recursesubdirs ignoreversion
Source: "{#Payload}\dictionaries\*"; DestDir: "{app}\dictionaries"; Flags: ignoreversion
Source: "{#Payload}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion
Source: "{#Payload}\BUILD-INFO.json"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Payload}\roms\README.md"; DestDir: "{app}\roms"; Flags: ignoreversion
Source: "{#Payload}\presets\*.vstpreset"; DestDir: "{app}\presets"; Flags: ignoreversion

Source: "{tmp}\sc01.bin"; DestDir: "{app}\roms"; ExternalSize: 512; Check: InstallSC01; Flags: external ignoreversion uninsneveruninstall
Source: "{tmp}\ssi263a.bin"; DestDir: "{app}\roms"; ExternalSize: 512; Check: InstallSSI263; Flags: external ignoreversion uninsneveruninstall

[Code]
const
  SC01Hash = '5daa68cc2b00ba8e86f8bb8b96e74518d6af12acb71c4c46b304e28f2479607d';
  SSIROMSize = 512;
  SSIActiveHash = '101d129a5f104e6190f2eca518bbf9ef65bf4ff92684d29eba56d9641aa02b0a';
  SSIPaddedHash = '9c3bba73319e1ed3652c85dac19874df04cbb72e62fdd63d6cbd7b34ff81f941';
  SSITextHash = '7bc71f63ec2019a9bbddd7d791b5f7dc58dff44b24e66037d045f5d60a019c11';
  SC01URL = 'https://raw.githubusercontent.com/astrocadester/Gorf/0e9830c101240217daede9fb7b0d1746b8e9e964/roms/sc01.bin';
  SSIURL = 'https://raw.githubusercontent.com/hasseily/appletini-one/8473af3a763c56f16138368d41b43b78a7c3bf01/hdl/apple/ssi263_sc02_rom.mem';

var
  NeedSC01, NeedSSI263: Boolean;

function InstallSC01: Boolean;
begin
  Result := NeedSC01;
end;

function InstallSSI263: Boolean;
begin
  Result := NeedSSI263;
end;

function ExistingHash(const Name: String): String;
var
  Path: String;
begin
  Path := ExpandConstant('{app}\roms\') + Name;
  Result := '';
  if FileExists(Path) then Result := Lowercase(GetSHA256OfFile(Path));
end;

function HexDigit(const Digit: Char): Integer;
begin
  case Digit of
    '0'..'9': Result := Ord(Digit) - Ord('0');
    'A'..'F': Result := Ord(Digit) - Ord('A') + 10;
    'a'..'f': Result := Ord(Digit) - Ord('a') + 10;
  else
    RaiseException('Unexpected SSI-263A data format.');
  end;
end;

procedure DecodeSSI;
var
  Lines: TArrayOfString;
  Line, Target: String;
  ROM: AnsiString;
  I, ByteCount: Integer;
begin
  if not LoadStringsFromFile(ExpandConstant('{tmp}\ssi263.mem'), Lines) then
    RaiseException('Could not read the SSI-263A download.');
  { AnsiString holds one byte per element. SaveStringToFile writes the
    buffer as-is, including zero bytes, without adding a BOM or newline. }
  SetLength(ROM, SSIROMSize);
  ByteCount := 0;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    Line := Trim(Lines[I]);
    if (Line <> '') and (Copy(Line, 1, 2) <> '//') then begin
      if (Length(Line) <> 2) or (ByteCount >= SSIROMSize) then
        RaiseException('Unexpected SSI-263A data format.');
      ByteCount := ByteCount + 1;
      ROM[ByteCount] := Chr(16 * HexDigit(Line[1]) + HexDigit(Line[2]));
    end;
  end;
  if ByteCount <> SSIROMSize then
    RaiseException('Incomplete SSI-263A data.');

  Target := ExpandConstant('{tmp}\ssi263a.bin');
  if not SaveStringToFile(Target, ROM, False) then
    RaiseException('Could not prepare the SSI-263A ROM.');
  if CompareText(GetSHA256OfFile(Target), SSIActiveHash) <> 0 then
    RaiseException('SSI-263A ROM checksum mismatch.');
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Hash: String;
begin
  Result := '';
  NeedSC01 := False;
  NeedSSI263 := False;
  try
    if WizardIsTaskSelected('sc01') then begin
      NeedSC01 := ExistingHash('sc01.bin') <> SC01Hash;
      if NeedSC01 then DownloadTemporaryFile(SC01URL, 'sc01.bin', SC01Hash, nil);
    end;
    if WizardIsTaskSelected('ssi263a') then begin
      Hash := ExistingHash('ssi263a.bin');
      NeedSSI263 := (Hash <> SSIActiveHash) and (Hash <> SSIPaddedHash);
      if NeedSSI263 then begin
        DownloadTemporaryFile(SSIURL, 'ssi263.mem', SSITextHash, nil);
        DecodeSSI;
      end;
    end;
  except
    Result := GetExceptionMessage + #13#10 +
      'Retry, or go back and clear the download option to install without it.';
  end;
end;
