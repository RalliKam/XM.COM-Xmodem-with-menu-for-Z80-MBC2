program XM;
{ XMODEM-128 fuer CP/M Plus, Z80 und eine VT100-Konsole.
  Alle vier Quelldateien auf dasselbe Laufwerk kopieren. In TURBO
  M = XM.PAS, O = Optionen, C = Com-file. Fuer die mitgelieferte
  COM-Datei: E = Endadresse 7FFF (32-KiB-Adressraum). Q = zurueck,
  C = bauen. Beim Neubau auf dem Zielrechner ist der Vorgabewert der
  dortigen TURBO-Installation ebenfalls geeignet.
  Die Includes begrenzen den Platzbedarf im Arbeitsspeicher des Editors.
  Start ohne Parameter: Menue mit Konsolenanschluss (/X0).
  XM [D:]NAME.EXT /R empfaengt ueber den Konsolenanschluss.
  XM [D:]NAME.EXT /S sendet ueber denselben Anschluss.
  /X0 kann weiterhin angegeben werden. /X1 waehlt den separaten
  AUX-Datenport sowohl im Menue als auch beim direkten Dateitransfer.
  Dazu auf der Gegenseite den XMODEM-Transfer im Terminalprogramm
  starten. Ein VT100 allein implementiert keinen XMODEM-Dateitransfer.
  Terminal: ANSI-Modus, 80x24. Im AUX-Betrieb AUXIN: und AUXOUT: auf den Datenport
  legen, gleiche Baudrate, 8 Datenbits, keine Paritaet, 1 Stoppbit.
  Der Datenweg muss alle 256 Werte durchlassen, auch XON, XOFF und ^Z.
  Klassisches XMODEM kennt die exakte Byte-Laenge des letzten Records
  nicht. Beide Richtungen erhalten alle 128 Bytes, auch abschliessende
  $1A oder $00. Bei Abbruch wird die neue Empfangsdatei entfernt.
  Diese Fassung ist fuer 10 MHz und den 115200-Baud-Konsolenport
  vorgesehen. Die Baudrate selbst stellt das BIOS bzw. IOS ein. }
const
  SOH = 1; EOT = 4; ACK = 6; NAK = 21; CAN = 24; AskCRC = 67;
  { Richtwert fuer den Z80 mit 10 MHz (4 MHz: ca. 1200). Ein Leerlaufpoll
    dauert je nach Bankwechsel, BIOS und Waitstates verschieden lang. Zum Abgleich den
    Abstand zweier 'C' auf der stillen Leitung messen (Soll: 3 s).
    Neuer Wert = alter Wert * 3 / gemessene Sekunden. Bei anderer
    Taktfrequenz proportional skalieren. Bereich 32..4000. }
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
  { Hinter SOH folgen Nummer, Komplement, Nutzdaten und 1..2 Pruefbytes. }
  RxFrame: array[0..131] of byte;
  StatGate, InGate: BIOSJump;
  MBCFlagAddr: integer;
  OldMBCFlag: byte;
  RetryReason: LineStr;
  { BIOS-Parameterblock fuer BDOS 50, als Bytefeld ohne Fuellbytes. }
  PB: array[0..7] of byte;
  FileTitle: NameStr;
  Problem, Extra, LastError: LineStr;
  Sending, CRCMode, FileOpen, Created, Saved: boolean;
  Seq, LastSeq: integer;
  { 16-Bit-Integer wuerden schon bei 32768 Bytes ueberlaufen.
    TP3-Real stellt ganze CP/M-Dateigroessen hier exakt dar. }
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
  { Der CCP legt die Anzahl der Zeichen bei $80, den Text ab $81 ab.
    Vor der ersten Diskettensuche kopieren: $80 ist auch Standard-DMA.
    Erst nach der vollstaendigen Pruefung darf eine Datei entstehen. }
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
        { Den Namen niemals durch Zuweisung an string[12] abschneiden:
          ein zu langer Name koennte sonst eine andere Datei bezeichnen. }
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
        { BDOS 109: HL enthaelt den alten Modus. Bits 1 und 3 verhindern
          die Auswertung von XON/XOFF und Ctrl-C durch das BDOS. }
        oldMode := BdosHL(109,$FFFF); Bdos(109,oldMode or $000A)
      end
      else StatusBox;
      if Sending then SendFile else ReceiveFile;
      { Bei lokalem Fehler die Gegenstelle aus ihrem Warten befreien.
        Nach einem bestaetigten Dateischluss bleibt die Datei erhalten. }
      if (Problem <> '') and not Saved then CancelWire;
      if ConsolePort then begin
        if not Sending then
          if MBCFlagAddr<>0 then mem[MBCFlagAddr] := OldMBCFlag;
        Bdos(109,oldMode)
      end
    end;
    FinishFile;
    { Tera Term kann die erste Meldung beim Schliessen des Transferfensters
      noch verschlucken. Nach RETURN im Hauptmenue nochmals anzeigen. }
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
  { BDOS 12 liefert die Versionsnummer in A: $31 fuer CP/M Plus 3.1.
    Auf aelteren Systemen nur eine Klartextmeldung ohne VT100-Steuerung. }
  if Bdos(12) < $30 then
    writeln('XMODEM requires CP/M 3 (CP/M Plus).')
  else begin
    Problem := ''; LastError := ''; FillChar(PB,SizeOf(PB),0);
    ReadCommand;
    Bdos(45,255);  { Fehler zurueckgeben, statt Warmstart auszufuehren. }
    Bdos(44,1);    { Genau ein 128-Byte-Record bei jedem Lese-/Schreibaufruf. }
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
    Bdos(26,$80);  { Standard-DMA der aufrufenden Umgebung. }
    if Problem<>'' then Bdos(108,$FF00)
  end
end.
