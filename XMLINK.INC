{ (C) Ralf Kammel 2026
  SPDX-License-Identifier: MIT

  Serial I/O. The BIOS function numbers below use Digital Research's
  zero-based numbering. BDOS 50 (C=$32, DE=address of PB) calls the BIOS in
  the correct bank on banked CP/M 3 systems. PB[0] holds the function, [1]
  holds A, [2..3] hold C,B, [4..5] hold E,D and [6..7] hold L,H. Unused
  register slots were cleared at startup. Bdos returns the BIOS result from
  A.
  For /X1, AUXIST=18, AUXOST=19, AUXIN=7 and AUXOUT=6. The default /X0 uses
  CONST=2, CONOST=17, CONIN=3 and CONOUT=4 on the console port. Separate
  status and data calls allow $00 to be received as data. BIOS CONOUT
  accepts all 256 byte values in register C. }
function AuxInReady: boolean;
begin
  if ConsolePort then PB[0] := 2 else PB[0] := 18;
  AuxInReady := Bdos(50,addr(PB))<>0
end;

function AuxOutReady: boolean;
begin
  if ConsolePort then PB[0] := 17 else PB[0] := 19;
  AuxOutReady := Bdos(50,addr(PB))<>0
end;

function AuxIn: integer;
begin
  if ConsolePort then PB[0] := 3 else PB[0] := 7;
  AuxIn := Bdos(50,addr(PB))
end;

procedure AuxOut(b: integer);
begin
  if ConsolePort then PB[0] := 4 else PB[0] := 6;
  PB[2] := b; Bdos(50,addr(PB))
end;

{ For direct UART access, replace the AUX branch in each of the four
  routines above. Keep the BIOS console driver for /X0. For an 8251
  initialized by the host system, use:
  AuxInReady := (Port[StatusPort] and $02) <> 0 (RxRDY)
  AuxOutReady := (Port[StatusPort] and $01) <> 0 (TxRDY)
  AuxIn := Port[DataPort]
  Port[DataPort] := b
  For a Z80 SIO, RR0 uses $01 for a received character and $04 for an empty
  transmit buffer. Consult the board schematic for control and data ports,
  channel selection and CTS wiring. Port addresses vary by board. }
procedure CheckEsc;
begin
  { With /X0, a keyboard poll would consume a payload byte or an ACK.
    GetControl recognizes ESC only where a control byte is allowed. }
  if not ConsolePort then
    if Bdos(6,$FF)=27 then Fail('Cancelled with ESC.')
end;

function GetByte(seconds: integer): integer;
var left: integer;
    ready: boolean;
begin
  { The sentinel -1 is outside the 8-bit data range. Read immediately when
    data is ready. Count polls and check the console while idle. }
  { Count down one second at a time. 12*3000 exceeds TP3's largest signed
    integer (32767). Leave the loop as soon as a byte arrives, even partway
    through a second. }
  left := PollsPerSec;
  repeat
    ready := AuxInReady;
    if not ready then begin
      IdleTick; left := left-1;
      if (left and 31)=0 then CheckEsc;
      if left=0 then begin seconds := seconds-1; left := PollsPerSec end
    end
  until ready or (seconds=0) or (Problem<>'');
  if ready then GetByte := AuxIn else GetByte := -1
end;

function GetControl(seconds: integer): integer;
var b: integer;
begin
  b := GetByte(seconds);
  if ConsolePort and (b=27) then Fail('Cancelled with ESC.');
  GetControl := b
end;

function HandshakeWait: integer;
begin
  { On a shared port, allow time to open the terminal program's transfer
    dialog after entering the command. }
  if ConsolePort then HandshakeWait := ReplyWait else HandshakeWait := StartWait
end;

procedure PutByte(b: integer);
var left: integer;
    ready: boolean;
begin
  { Bound the wait for AUXOUT: even if CTS stays low. Send only after
    AUXOST reports ready. }
  if Problem='' then begin
    left := 2*PollsPerSec;
    repeat
      ready := AuxOutReady;
      if not ready then begin
        IdleTick; left := left-1;
        if (left and 31)=0 then CheckEsc
      end
    until ready or (left=0) or (Problem<>'');
    if Problem='' then
      if ready then AuxOut(b) else Fail('Timed out waiting for the output port.')
  end
end;

procedure CancelWire;
var i,left: integer;
begin
  { Send five CAN bytes so peers waiting for three consecutive CANs also
    see a cancellation. The error flag remains set, so PutByte would refuse
    to send. }
  for i := 1 to 5 do begin
    left := PollsPerSec;
    while (left>0) and not AuxOutReady do begin IdleTick; left := left-1 end;
    if left>0 then AuxOut(CAN)
  end
end;

function CheckValue: integer;
var i,bitno,v: integer;
begin
  { CRC-16/XMODEM uses polynomial $1021, an initial value of 0, MSB first,
    no reflection and no final XOR. Include only the 128 payload bytes. TP3
    integers have 16 bits and SHL discards carry. Before each shift, the
    sign indicates the old value of bit 15. }
  v := 0;
  for i := 0 to 127 do
    if CRCMode then begin
      v := v xor (DataBuf[i] shl 8);
      for bitno := 1 to 8 do
        if v<0 then v := (v shl 1) xor $1021 else v := v shl 1
    end
    else v := (v+DataBuf[i]) and 255;
  CheckValue := v
end;

procedure Advance;
begin
  Blocks := Blocks+1.0; LastSeq := Seq; Seq := (Seq+1) and 255;
  if not ConsolePort then Meter
end;

procedure SendPacket(check: integer);
var i: integer;
begin
  PutByte(SOH); PutByte(Seq); PutByte(255-Seq);
  for i := 0 to 127 do begin
    if (i and 15)=0 then CheckEsc;
    PutByte(DataBuf[i])
  end;
  if CRCMode then PutByte((check shr 8) and 255);
  PutByte(check and 255)
end;

procedure SendFile;
var k,tries,check,noise: integer;
    started,ending,ok: boolean;
begin
  { The receiver selects the mode: 'C' requests CRC and NAK requests a
    checksum. }
  started := false; tries := 0;
  repeat
    k := GetControl(HandshakeWait);
    if (k=AskCRC) or (k=NAK) then begin
      CRCMode := k=AskCRC; started := true;
      if not ConsolePort then ShowMode
    end
    else if k=CAN then Fail('Transfer cancelled by the other end.')
    else if Problem='' then begin tries := tries+1; CountError end
  until started or (tries=RetryMax) or (Problem<>'');
  if not started then Fail('No XMODEM start character received.');
  ending := false;
  while (Problem='') and not Saved do begin
    CheckEsc;
    ending := Blocks=Total;
    if not ending then begin
      { BDOS 20 advances the FCB by one record. A read error before the
        length reported by BDOS 35 must not trigger EOT. }
      if Bdos(20,addr(DiskFCB))<>0 then Fail('Error reading the source file.')
      else check := CheckValue
    end;
    ok := false; tries := 0;
    while (Problem='') and not ok and (tries<RetryMax) do begin
      { After NAK or timeout, resend the same buffer with the same sequence
        number. EOT uses the same retry loop, including the NAK/EOT/ACK
        exchange. }
      if ending then PutByte(EOT) else SendPacket(check);
      if Problem='' then begin
        { A slow drive may leave a second startup 'C' in the input queue.
          Wait for ACK, NAK, CAN or the actual timeout and ignore isolated
          noise. }
        noise := 0;
        repeat
          k := GetControl(ReplyWait); noise := noise+1;
          if k>=0 then CheckEsc
        until (k<0) or (k=ACK) or (k=NAK) or (k=CAN) or
              (noise=16) or (Problem<>'');
        if k=CAN then Fail('Transfer cancelled by the other end.')
        else if k=ACK then ok := true
        else if Problem='' then begin tries := tries+1; CountError end
      end
    end;
    if not ok then Fail('No acknowledgement after retries.')
    else if ending then begin Saved := true; if not ConsolePort then Meter end
    else Advance
  end
end;

procedure InitConsoleInput;
var warm,slot,body,flag: integer;
    modeGate: BIOSJump;
begin
  { CP/M 3 allows direct calls to CONST and CONIN. The word at 0001H points
    to the WBOOT jump (BIOS entry 1). The next two entries are three bytes
    apart. CALL enters each small JP vector in RAM. The BIOS returns
    directly to the receive loop with RET. }
  warm := mem[1]+(mem[2] shl 8);
  StatGate.op := $C3; StatGate.vector := warm+3;
  InGate.op := $C3; InGate.vector := warm+6;
  { On the MBC2, CONST7 treats every $FF as an empty-input marker. CONST8
    checks IOS status first, so $FF can pass as data. The MBC2 XMODEM port
    selects this mode through CNSTMD at BIOS base+$5A. This entry is
    specific to the MBC2. Check both the jump table and the entire routine
    before calling it. The BIOS build determines the absolute address of
    the mode byte. See MBC2 BIOSKRNL.ASM/LIS (CNSTMD) and CHARIO.ASM
    (CONST7/8). }
  MBCFlagAddr := 0; slot := warm+$57; body := slot+9;
  if (mem[slot]=$C3) and (mem[slot+1]=lo(body)) and (mem[slot+2]=hi(body)) and
     (mem[slot+3]=$C3) and (mem[slot+4]=0) and (mem[slot+5]=0) and
     (mem[slot+6]=$C3) and (mem[slot+7]=0) and (mem[slot+8]=0) and
     (mem[body]=$F5) and (mem[body+1]=$3E) and (mem[body+2]=1) and
     (mem[body+3]=$32) and (mem[body+6]=$F1) and (mem[body+7]=$C9) then begin
    { PUSH AF / LD A,1 / LD (flag),A / POP AF / RET. Save the previous
      8-bit mode setting so it can be restored even after cancellation. }
    flag := mem[body+4]+(mem[body+5] shl 8);
    if flag<>0 then begin
      OldMBCFlag := mem[flag]; MBCFlagAddr := flag;
      modeGate.op := $C3; modeGate.vector := slot;
      inline($CD/modeGate)
    end
  end
end;

function ReadPacket(var number: integer): boolean;
var need,missing: byte;
    gap,i,b,want: integer;
    ok: boolean;
begin
  { SOH has been read. Treat ESC, CAN and NUL as data inside the frame.
    Buffer the full frame before calculating the check value or writing to
    disk. The earlier Pascal loop called BDOS 50 twice per byte, which
    could let the FIFO overflow during fast bursts. }
  need := 131; if CRCMode then need := 132;
  if ConsolePort then begin
    { Gap counts short BIOS polls rather than IdleTicks. It bounds the wait
      even when a byte is missing in the middle of a packet. }
    { The Z80 code uses DE as an unsigned 16-bit counter. 3000 shl 4 gives
      the bit pattern for 48000 idle polls. }
    gap := PollsPerSec shl 4;
    inline(
    $21/RxFrame/             { begin: LD HL,RxFrame  ; next write address }
    $3A/Need/                { LD A,(Need)       ; byte count after SOH }
    $47/                     { LD B,A }
    $ED/$5B/Gap/             { byte: LD DE,(Gap) ; timeout for this byte }
    $C5/$D5/$E5/             { poll: PUSH BC,DE,HL ; BIOS may change these registers }
    $CD/StatGate/            { CALL StatGate     ; BIOS CONST returns status in A }
    $B7/                     { OR A              ; Z=1 if no byte is ready }
    $28/$0C/                 { JR Z,idle }
    $CD/InGate/              { CALL InGate       ; BIOS CONIN returns all 8 bits in A }
    $E1/$D1/$C1/             { POP HL,DE,BC }
    $77/$23/                 { LD (HL),A / INC HL }
    $10/$E9/                 { DJNZ byte         ; B reaches zero at end of frame }
    $18/$08/                 { JR done }
    $E1/$D1/$C1/             { idle: POP HL,DE,BC }
    $1B/$7A/$B3/             { DEC DE / LD A,D / OR E }
    $20/$E3/                 { JR NZ,poll        ; zero means the frame timed out }
    $78/$32/Missing)         { done: LD A,B / LD (Missing),A }
  end
  else begin
    { Use GetByte for AUX so custom port drivers still work. }
    i := 0; b := 0;
    while (i<need) and (b>=0) and (Problem='') do begin
      b := GetByte(1);
      if b>=0 then begin RxFrame[i] := b; i := i+1 end
    end;
    missing := need-i
  end;
  ok := false; number := -1;
  if missing<>0 then
    RetryReason := 'Short packet: '+Num(need-missing)+' of '+Num(need)+' bytes after SOH.'
  else begin
    number := RxFrame[0];
    if number+RxFrame[1]<>255 then RetryReason := 'Invalid block header.'
    else begin
      move(RxFrame[2],DataBuf,128); want := CheckValue;
      if CRCMode then begin
        ok := (((want shr 8) and 255)=RxFrame[130]) and ((want and 255)=RxFrame[131]);
        if not ok then RetryReason := 'CRC mismatch.'
      end
      else begin
        ok := (want and 255)=RxFrame[130];
        if not ok then RetryReason := 'Checksum mismatch.'
      end
    end
  end;
  ReadPacket := ok
end;

procedure Drain;
var k,n: integer;
begin
  { Before sending NAK, discard the damaged packet's tail until the line
    has been quiet for about a second. Bound the total wait even under
    continuous noise and keep checking ESC independently of incoming data. }
  n := 0;
  repeat
    k := GetByte(1); n := n+1;
    if (n and 15)=0 then CheckEsc
  until (k<0) or (n=512) or (Problem<>'');
  if n=512 then Fail('Receive line did not go idle.')
end;

procedure EndReceive;
var k,n: integer;
begin
  { EOT is valid before block 1 for an empty file. Close the file and flush
    all CP/M write buffers before acknowledging success. }
  CloseFile;
  if Problem='' then
    if Bdos(48,0)<>0 then Fail('Error flushing disk buffers.');
  if Problem='' then begin
    Saved := true; PutByte(ACK);
    if Problem='' then begin
      if not ConsolePort then begin
        AtPos(18,3); CSI('0K'); TextOut('File saved. Final acknowledgement sent.')
      end;
      { If the ACK is lost, the sender repeats EOT after its reply timeout.
        On AUX, listen for one more such interval. Once the file is safely
        closed, ESC ends only this final wait. }
      n := 0;
      repeat
        k := GetByte(ReplyWait+2); n := n+1;
        if k=EOT then PutByte(ACK)
      until (k<>EOT) or (n=RetryMax) or (Problem<>'');
      if Problem='Cancelled with ESC.' then Problem := ''
    end;
    if Problem<>'' then Extra := 'File saved. Final acknowledgement could not be confirmed.'
  end
end;

procedure ReceiveFile;
var k,request,tries,number: integer;
    started,valid: boolean;
begin
  { A request of -1 means listen only. Send ACK after both the disk write
    and status update so the next block cannot arrive while the screen is
    being drawn, even on AUX hardware without a FIFO. }
  CRCMode := true; if not ConsolePort then ShowMode;
  started := false; tries := 0; request := AskCRC; RetryReason := '';
  while (Problem='') and not Saved do begin
    CheckEsc;
    if request>=0 then PutByte(request);
    request := -1;
    if started then k := GetControl(ReplyWait+2) else k := GetControl(StartWait);
    if Problem='' then begin
      if k=CAN then Fail('Transfer cancelled by the other end.')
      else if k=EOT then EndReceive
      else begin
        valid := false;
        if k=SOH then begin
          { The first SOH fixes the trailer length for the transfer, even
            if that first transmission is damaged. }
          if not started then tries := 0;
          started := true; valid := ReadPacket(number)
        end;
        if k<0 then RetryReason := 'No packet header received.';
        if (k>=0) and (k<>SOH) then RetryReason := 'Unexpected byte before packet.';
        if Problem='' then
          if valid then begin
            if number=Seq then begin
              if Bdos(21,addr(DiskFCB))<>0 then Fail('Write error or disk full.')
              else begin Advance; tries := 0; request := ACK end
            end
            else if (Blocks>0) and (number=LastSeq) then begin
              { A lost ACK can cause a duplicate block. Acknowledge it
                again without writing it twice. Limit consecutive
                duplicates as well. }
              CountError; tries := tries+1; request := ACK;
              RetryReason := 'Repeated copy of the previous block.'
            end
            else Fail('Unexpected block number. Transfer out of sync.')
          end
          else begin
            CountError; tries := tries+1;
            if k>=0 then Drain;
            if not started and CRCMode and (tries>=CRCTries) then begin
              CRCMode := false; if not ConsolePort then ShowMode
            end;
            if not started and CRCMode then request := AskCRC else request := NAK
          end;
        { Short startup intervals help when Tera Term receives the first
          'C' before its file dialog opens. Allow the user about 90 seconds
          to choose the file. }
        if ((started and (tries>=RetryMax)) or
            ((not started) and (tries>=3*RetryMax))) and (Problem='') then
          Fail('Block '+Num(Seq)+': '+RetryReason)
      end
    end
  end
end;
