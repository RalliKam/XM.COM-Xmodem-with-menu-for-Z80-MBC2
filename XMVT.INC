{ VT100-Konsole. Die Datenleitung wird hier nirgends angesprochen.
  BDOS-Aufrufe von Turbo setzen C auf die Funktionsnummer und DE auf
  das zweite Argument. Bei einem Zeichen ist nur E von Bedeutung.
  Funktion 6 mit E=$00..$7F gibt das Byte direkt auf CONOUT: aus.
  Auch ESC erreicht so den VT100 ohne Terminalfilter der Pascal-RTL. }
procedure PutCh(c: char);
begin
  Bdos(6,ord(c))
end;

procedure TextOut(s: LineStr);
var i: integer;
begin
  for i := 1 to length(s) do PutCh(s[i])
end;

procedure CSI(s: LineStr);
begin
  PutCh(chr(27)); PutCh('['); TextOut(s)
end;

function Num(n: integer): LineStr;
var s: LineStr;
begin
  str(n,s); Num := s
end;

function Large(n: real): LineStr;
var s: LineStr;
begin
  str(n:1:0,s); Large := s
end;

procedure AtPos(row,col: integer);
begin
  { CUP: ESC [ Zeile ; Spalte H. Der Ursprung ist (1,1). }
  CSI(Num(row)+';'+Num(col)+'H')
end;

procedure Heading(s: LineStr);
begin
  { SGR 0 normal, ED 2 ganze Anzeige loeschen, CUP H nach Hause.
    SGR 1 = fett/hell, 4 = unterstrichen, 5 = blinkend, 7 = invers.
    Die Wirkung der Attribute haengt auch vom Setup des VT100 ab. }
  CSI('0m'); CSI('?6l'); CSI('2J'); CSI('H'); AtPos(2,3);
  CSI('1;4m'); TextOut(s); CSI('0m')
end;

function Key: char;
begin
  { CP/M 3: BDOS 6 mit E=$FD wartet auf CONIN:, ohne lokales Echo. }
  Key := chr(Bdos(6,$FD) and $7F)
end;

procedure IdleTick;
begin
  { LD B,72 / DJNZ auf sich selbst: 7+71*13+8 = 938 Z80-Takte,
    also 0,094 ms bei 10 MHz (0,235 ms bei 4 MHz), plus Pascal und BIOS.
    Nur im Leerlauf benutzen: bereits gepufferte Bytes sofort abholen.
    Inline laesst hier ausschliesslich das Register B veraendert. }
  inline($06/$48/$10/$FE)
end;

function KeySoon: char;
var n,k: integer;
begin
  { Eine echte serielle Tastatur liefert ESC und '[' zeitversetzt.
    E=$FF liest ohne Warten; A=0 bedeutet hier: keine Taste.
    Nur die Dateiauswahl benoetigt dieses kurze ESC-Zeitfenster. }
  n := PollsPerSec div 3;
  repeat
    k := Bdos(6,$FF); n := n-1;
    if k=0 then IdleTick
  until (k <> 0) or (n = 0);
  KeySoon := chr(k and $7F)
end;

function NavKey: char;
var k,p: char;
begin
  { Interne Richtungscodes A/B/C/D. Echte Cursor-Tasten liefern
    ESC [ A..D oder im DEC-Anwendungsmodus ESC O A..D. }
  k := Key;
  if k = #27 then begin
    p := KeySoon;
    if (p = '[') or (p = 'O') then begin
      k := KeySoon;
      if not (k in ['A'..'D']) then k := #0
    end
    else if p <> #0 then k := #0
  end
  else if not (k in [#13]) then k := #0;
  NavKey := k
end;

procedure Notice(s: LineStr);
var k: char;
begin
  AtPos(21,3); CSI('0K');
  if Problem<>'' then CSI('1;5m') else CSI('1m');
  TextOut(s); CSI('0m');
  AtPos(22,3); TextOut('Press RETURN for the main menu');
  repeat k := Key until k = #13
end;

procedure Fail(s: LineStr);
begin
  { Die erste Ursache behalten, auch falls die Nacharbeit fehlschlaegt. }
  if Problem = '' then Problem := s
end;

procedure ShowMode;
begin
  AtPos(8,21);
  if CRCMode then TextOut('CRC-16/XMODEM') else TextOut('Checksum     ')
end;

procedure Meter;
var pct,i: integer;
    wheel: string[4];
begin
  { Nur bestaetigte bzw. bereits geschriebene Bloecke zaehlen.
    LastSeq ist das 8-Bit-Feld auf der Leitung und springt 255 -> 0.
    Blocks laeuft ueber diesen Sprung hinweg ohne Ruecksetzung weiter. }
  AtPos(10,21); TextOut(Num(LastSeq)+'  ');
  AtPos(11,21); TextOut(Large(Blocks));
  AtPos(12,21); TextOut(Large(Blocks*128.0));
  AtPos(15,5);
  if Sending then begin
    pct := 0;
    if Total > 0 then pct := trunc((Blocks*100.0)/Total)
    else if Saved then pct := 100;
    PutCh('[');
    for i := 1 to 25 do
      if i <= pct div 4 then PutCh('#') else PutCh('.');
    TextOut('] '+Num(pct)+'%  ')
  end
  else begin
    wheel := '|/-\';
    TextOut('['); PutCh(wheel[(LastSeq mod 4)+1]); TextOut(']')
  end
end;

procedure CountError;
begin
  Errors := Errors+1.0;
  if not ConsolePort then begin AtPos(13,21); TextOut(Large(Errors)) end
end;

procedure StatusBox;
var r: integer;
    border: LineStr;
begin
  Heading('XM  /  File transfer');
  border := '+----------------------------------------------------------+';
  AtPos(4,3); TextOut(border);
  for r := 5 to 15 do begin
    AtPos(r,3); PutCh('|'); AtPos(r,3+length(border)-1); PutCh('|')
  end;
  AtPos(16,3); TextOut(border);
  AtPos(5,5); TextOut('File            '+FileTitle);
  AtPos(6,5); TextOut('Direction       ');
  if Sending then TextOut('Sending') else TextOut('Receiving');
  AtPos(8,5); TextOut('Check mode      Negotiating');
  AtPos(10,5); TextOut('Block number');
  AtPos(11,5); TextOut('Blocks');
  AtPos(12,5); TextOut('Payload bytes');
  AtPos(13,5); TextOut('Errors          0');
  AtPos(18,3); TextOut('Press ESC to cancel the transfer.');
  Meter
end;
