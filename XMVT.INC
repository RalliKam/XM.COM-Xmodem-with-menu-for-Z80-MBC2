{ (C) Ralf Kammel 2026
  SPDX-License-Identifier: MIT

  VT100 console display and keyboard routines. Turbo Pascal passes the BDOS
  function number in C and the second argument in DE. For character I/O,
  only E is significant. BDOS 6 with E=$00..$7F sends the byte directly to
  CONOUT:, so ESC reaches the VT100 without passing through the Pascal
  runtime's terminal filters. }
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
  { CUP positions the cursor with ESC [ row ; column H. Row and column
    numbers start at 1. }
  CSI(Num(row)+';'+Num(col)+'H')
end;

procedure Heading(s: LineStr);
begin
  { SGR 0 resets attributes, ED 2 clears the display and CUP with no
    arguments moves the cursor home. SGR 1 selects bold/bright, 4
    underline, 5 blink and 7 reverse video. The terminal setup also affects
    how these attributes appear. }
  CSI('0m'); CSI('?6l'); CSI('2J'); CSI('H'); AtPos(2,3);
  CSI('1;4m'); TextOut(s); CSI('0m')
end;

function Key: char;
begin
  { On CP/M 3, BDOS 6 with E=$FD waits for a byte from CONIN: without echo. }
  Key := chr(Bdos(6,$FD) and $7F)
end;

procedure IdleTick;
begin
  { LD B,72 followed by DJNZ back to itself takes 7+71*13+8 = 938 Z80 clock
    cycles, about 0.094 ms at 10 MHz or 0.235 ms at 4 MHz, plus Pascal and
    BIOS overhead. Delay only while idle so buffered bytes are read
    immediately. The inline code changes only B. }
  inline($06/$48/$10/$FE)
end;

function KeySoon: char;
var n,k: integer;
begin
  { On a serial keyboard, ESC and '[' arrive separately. E=$FF reads
    without waiting and A=0 means no key is ready. Only the file picker
    needs this short interval to distinguish ESC from a cursor sequence. }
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
  { Return A/B/C/D as internal direction codes. Cursor keys send ESC [ A..D
    in normal mode or ESC O A..D in DEC application mode. }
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
  { Keep the first error even if cleanup also fails. }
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
  { Count only acknowledged or successfully written blocks. LastSeq holds
    the 8-bit sequence number from the wire and wraps from 255 to 0. Blocks
    keeps counting across that boundary. }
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