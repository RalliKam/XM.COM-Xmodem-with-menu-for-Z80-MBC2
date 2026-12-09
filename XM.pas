program XM;
{ (C) Ralf Kammel 2026
  SPDX-License-Identifier: MIT

  XMODEM-128 for CP/M Plus on a Z80 with a VT100 console.
  Copy all four source files to one drive. In TURBO, press M and enter
  XM.PAS. Press O for Options and C for Com-file. To reproduce the
  distributed binary, use E to set the end address to 7FFF (32 KiB address
  space). Press Q to return and C to compile. When building on the target
  machine, its local TURBO installation's default end address is also
  suitable. The include files keep the main source small enough for the
  editor.
  Run XM without arguments to open the menu on the console port (/X0). XM
  [D:]NAME.EXT /R receives a file and XM [D:]NAME.EXT /S sends one. /X0 is
  optional. /X1 selects a separate AUX data port for either menu or
  command-line transfers. Start the matching XMODEM transfer in the remote
  terminal program. A VT100 terminal alone cannot transfer files.
  Set the terminal to ANSI mode, 80 columns by 24 rows. For AUX transfers,
  assign AUXIN: and AUXOUT: to the data port. Match baud rates and use 8
  data bits, no parity and one stop bit. The link must pass all 256 byte
  values, including XON, XOFF and Ctrl-Z.
  Classic XMODEM does not transmit the exact length of the last record.
  Both directions preserve all 128 bytes, including any trailing $1A or
  $00. An aborted receive removes the newly created file.
  The timing constants target a 10 MHz Z80 with a 115200-baud console. The
  BIOS or IOS sets the baud rate. }
const
  SOH = 1; EOT = 4; ACK = 6; NAK = 21; CAN = 24; AskCRC = 67;
  { Initial calibration for a 10 MHz Z80 (about 1200 at 4 MHz). The cost of
    an idle poll depends on bank switching, the BIOS and wait states.
    Measure the interval between two 'C' requests on an idle line. The
    target is 3 seconds. Set the new value to the old value times 3 divided
    by the measured interval in seconds. Scale in proportion to clock speed
    and keep the result within 32..4000. }
  PollsPerSec = 3000;
  RetryMax = 10; CRCTries = 3; StartWait = 3; ReplyWait = 10;
  Cols = 4; Rows = 12; PageSize = 48;
type
  NameStr = string[12];
  LineStr = string[79];
  FCBType = array[0..35] of byte;
  Sector = array[0..127] of byte;
  BIOSJump = packed record op: byte; vector: integer end;
var
  DiskFCB: FCBType;
  DataBuf: Sector;
  { SOH is followed by the block number, its complement, the payload and
    one or two check bytes. }
  RxFrame: array[0..131] of byte;
  StatGate, InGate: BIOSJump;
  MBCFlagAddr: integer;
  OldMBCFlag: byte;
  RetryReason: LineStr;
  { BIOS parameter block for BDOS 50. A byte array keeps the register
    fields contiguous. }
  PB: array[0..7] of byte;
  FileTitle: NameStr;
  Problem, Extra, LastError: LineStr;
  Sending, CRCMode, FileOpen, Created, Saved: boolean;
  Seq, LastSeq: integer;
  { A signed 16-bit integer overflows at 32768 bytes. TP3 Real can
    represent every possible CP/M file size exactly. }
  Blocks, Total, Errors: real;
  MenuKey: char;
  ConsolePort, Direct: boolean;
  FileDrive: byte;
  CmdName: NameStr;
  CmdDir: char;

{$I XMVT.INC}
{$I XMDISK.INC}
{$I XMLINK.INC}

procedure ReadCommand;
var tail,token: string[127];
    n,i,j,dot: integer;
    c: char;
begin
  { The CCP stores the command length at $80 and the text starting at $81.
    Copy the command before the first directory search because $80 is also
    the default DMA address. Validate the entire command before creating a
    file. }
  n := mem[$80]; tail := '';
  if n>127 then Fail('Command line too long.')
  else for i := 1 to n do tail := tail+upcase(chr(mem[$80+i]));
  i := 1; CmdDir := ' '; CmdName := ''; ConsolePort := true; FileDrive := 0;
  while (i<=n) and (Problem='') do begin
    c := tail[i];
    if c<=' ' then i := i+1
    else begin
      token := '';
      repeat
        token := token+tail[i]; i := i+1;
        if i<=n then c := tail[i] else c := ' '
      until c<=' ';
      if token='/X0' then ConsolePort := true
      else if token='/X1' then ConsolePort := false
      else if (token='/R') or (token='/S') then begin
        if CmdDir<>' ' then Fail('Specify one transfer direction.');
        CmdDir := token[2]
      end
      else if token[1]='/' then Fail('Unknown command-line option.')
      else if CmdName<>'' then Fail('Specify one filename.')
      else begin
        if pos(':',token)=2 then begin
          if token[1] in ['A'..'P'] then FileDrive := ord(token[1])-64
          else Fail('Invalid drive. Use A through P.');
          delete(token,1,2)
        end;
        { Check the length before assigning to string[12]. Truncating a
          long name could silently select a different file. }
        dot := pos('.',token);
        if (length(token)=0) or (length(token)>12) or
           ((dot=0) and (length(token)>8)) or (dot=1) or (dot>9) or
           ((dot>0) and ((dot=length(token)) or (length(token)-dot>3))) then
          Fail('Invalid 8.3 filename.');
        for j := 1 to length(token) do
          if (j<>dot) and not (token[j] in ['A'..'Z','0'..'9','-','_','$','#','!','@']) then
            Fail('Invalid character in filename.');
        if Problem='' then CmdName := token
      end
    end
  end;
  Direct := (CmdDir<>' ') or (CmdName<>'');
  if Direct and ((CmdDir=' ') or (CmdName='')) then
    Fail('Specify a filename and either /R or /S.')
end;

procedure Transfer(ToWire: boolean);
var oldMode: integer;
begin
  Sending := ToWire;
  FileOpen := false; Created := false; Saved := false;
  Seq := 1; LastSeq := 0; Blocks := 0; Total := 0; Errors := 0;
  Problem := ''; Extra := ''; FileTitle := '';
  if Direct then FileTitle := CmdName
  else if Sending then PickFile else InputName;
  if FileTitle <> '' then begin
    PrepareFile;
    if Problem = '' then begin
      if ConsolePort then begin
        if not Direct then begin AtPos(13,1); CSI('0J') end;
        TextOut(#13#10+'File: ');
        if FileDrive<>0 then TextOut(chr(64+FileDrive)+':');
        TextOut(FileTitle+#13#10);
        if not Sending then begin
          InitConsoleInput;
          if MBCFlagAddr<>0 then TextOut('MBC2 console: 8-bit receive mode.'+#13#10)
        end;
        if Sending then TextOut('Start XMODEM Receive in your terminal program.')
        else TextOut('Start XMODEM Send in your terminal program.');
        TextOut(#13#10+'Use the terminal program to cancel.'+#13#10);
        { BDOS 109 returns the previous console mode in HL. Setting bits 1
          and 3 disables BDOS handling of XON/XOFF and Ctrl-C. }
        oldMode := BdosHL(109,$FFFF); Bdos(109,oldMode or $000A)
      end
      else StatusBox;
      if Sending then SendFile else ReceiveFile;
      { On a local error, release the remote peer from its wait. Keep a
        received file once its close has been acknowledged. }
      if (Problem <> '') and not Saved then CancelWire;
      if ConsolePort then begin
        if not Sending then
          if MBCFlagAddr<>0 then mem[MBCFlagAddr] := OldMBCFlag;
        Bdos(109,oldMode)
      end
    end;
    FinishFile;
    { Tera Term may consume the first message as its transfer window
      closes. Display it again in the main menu after RETURN. }
    LastError := Problem;
    if Direct then begin
      TextOut(#13#10);
      if Problem='' then TextOut('Transfer complete. '+Large(Blocks*128.0)+' bytes.')
      else TextOut(Problem);
      if Extra<>'' then TextOut(#13#10+Extra);
      TextOut(#13#10)
    end
    else if Problem = '' then Notice('Transfer complete.')
    else begin
      AtPos(19,3); TextOut(Extra);
      Notice(Problem)
    end
  end
end;

begin
  { BDOS 12 returns the version in A ($31 for CP/M Plus 3.1). On older
    systems, print a plain message without VT100 control sequences. }
  if Bdos(12) < $30 then
    writeln('XMODEM requires CP/M 3 (CP/M Plus).')
  else begin
    Problem := ''; LastError := ''; FillChar(PB,SizeOf(PB),0);
    ReadCommand;
    Bdos(45,255);  { Return disk errors to the program instead of performing a warm boot. }
    Bdos(44,1);    { Transfer exactly one 128-byte record per BDOS read or write. }
    if Problem<>'' then begin
      TextOut(Problem+#13#10);
      TextOut('Usage: XM [drive:]filename /R [/X0|/X1]'+#13#10);
      TextOut('       XM [drive:]filename /S [/X0|/X1]'+#13#10)
    end
    else if Direct then Transfer(CmdDir='S')
    else begin
      repeat
        Problem := ''; Heading('XM  /  Main menu');
        AtPos(5,5); TextOut('Drive '); PutCh(chr(65+Bdos(25)));
        TextOut(':    User '); TextOut(Num(Bdos(32,255)));
        if ConsolePort then TextOut('    Transfer port: Console (/X0, default)')
        else TextOut('    Transfer port: AUX (/X1)');
        AtPos(8,5); TextOut('S   Send file');
        AtPos(10,5); TextOut('R   Receive file');
        AtPos(12,5); TextOut('D   Change drive');
        AtPos(14,5); TextOut('Q   Quit');
        if LastError<>'' then begin
          AtPos(17,5); TextOut('Last transfer error:');
          AtPos(18,5); TextOut(LastError)
        end;
        MenuKey := upcase(Key);
        case MenuKey of
          'S': Transfer(true);
          'R','E': Transfer(false);
          'D','L': ChangeDrive
        end
      until MenuKey in ['Q','B'];
      CSI('0m'); CSI('2J'); CSI('H')
    end;
    Bdos(26,$80);  { Restore the caller's default DMA address. }
    if Problem<>'' then Bdos(108,$FF00)
  end
end.
