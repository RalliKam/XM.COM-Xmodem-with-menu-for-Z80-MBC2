{ AUX-Schicht. Die BIOS-Nummern unten sind die nullbasierten Nummern
  von Digital Research. BDOS 50 (C=$32, DE=Adresse von PB) wechselt
  auch bei gebanktem CP/M 3 in den richtigen BIOS-Kontext.
  PB[0]=Funktion, [1]=A, [2..3]=C,B, [4..5]=E,D, [6..7]=L,H.
  Unbenutzte Register wurden beim Start genullt. Bdos liefert BIOS-A.
  /X1: AUXIST=18, AUXOST=19, AUXIN=7 und AUXOUT=6.
  Standard /X0: CONST=2, CONOST=17, CONIN=3 und CONOUT=4 am Konsolenport.
  Status und Daten sind getrennte Abfragen, damit auch $00 als Nutzbyte
  lesbar ist. BIOS-CONOUT nimmt alle 256 Werte im Register C an. }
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

{ Bei direkter UART-Anbindung nur den AUX-Pfad der vier Routinen
  oben ersetzen; /X0 soll weiter den BIOS-Konsolentreiber benutzen.
  Beispiel 8251 nach Initialisierung durch das eigene System:
    AuxInReady  := (Port[StatusPort] and $02) <> 0   (RxRDY)
    AuxOutReady := (Port[StatusPort] and $01) <> 0   (TxRDY)
    AuxIn       := Port[DatenPort]
    Port[DatenPort] := b
  Beim Z80 SIO gelten im RR0 andere Masken: $01 fuer Empfangszeichen
  und $04 fuer freien Sendepuffer. Steuer-/Datenport, Kanal und ggf.
  CTS nach Schaltplan bestimmen. Es gibt keine universelle Portadresse. }
procedure CheckEsc;
begin
  { /X0: ein Tastaturpoll wuerde ein Nutzbyte oder ACK verbrauchen.
    GetControl wertet ESC nur dort aus, wo ein Steuerzeichen erlaubt ist. }
  if not ConsolePort then
    if Bdos(6,$FF)=27 then Fail('Cancelled with ESC.')
end;

function GetByte(seconds: integer): integer;
var left: integer;
    ready: boolean;
begin
  { -1 liegt ausserhalb aller gueltigen 8-Bit-Werte. Im schnellen
    Pfad sofort lesen, bei Leerlauf zaehlen und die Konsole abfragen. }
  { Sekunden einzeln herunterzaehlen. 12*3000 waere groesser als der
    groesste positive TP-Integer (32767). Bei einem empfangenen Byte
    verlassen wir die Schleife sofort, auch mitten in einer Sekunde. }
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
  { Am gemeinsamen Anschluss muss der Benutzer nach der Eingabe des
    Kommandos noch das Transferfenster im Terminalprogramm oeffnen. }
  if ConsolePort then HandshakeWait := ReplyWait else HandshakeWait := StartWait
end;

procedure PutByte(b: integer);
var left: integer;
    ready: boolean;
begin
  { Ein nicht bereites AUXOUT: darf auch bei fehlendem CTS die
    Oberflaeche nicht unbegrenzt blockieren. Erst nach AUXOST senden. }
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
  { Fuenf CAN erreichen auch Sender, die drei CAN in Folge erwarten.
    Der Fehlerstatus bleibt gesetzt; PutByte waere jetzt gesperrt. }
  for i := 1 to 5 do begin
    left := PollsPerSec;
    while (left>0) and not AuxOutReady do begin IdleTick; left := left-1 end;
    if left>0 then AuxOut(CAN)
  end
end;

function CheckValue: integer;
var i,bitno,v: integer;
begin
  { CRC-16/XMODEM: Polynom $1021, Startwert 0, MSB zuerst,
    keine Spiegelung und kein finales XOR. Nur die 128 Datenbytes
    gehen ein. TP3-Integer hat 16 Bits; SHL verwirft den Uebertrag.
    Vor dem Schieben zeigt das Vorzeichen das bisherige Bit 15 an. }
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
  { Empfaenger bestimmt das Verfahren: 'C' fordert CRC an, NAK Summe. }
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
      { BDOS 20 rueckt den FCB um genau einen Record vor. Ein Fehler
        vor der von BDOS 35 gemeldeten Laenge darf kein EOT ausloesen. }
      if Bdos(20,addr(DiskFCB))<>0 then Fail('Error reading the source file.')
      else check := CheckValue
    end;
    ok := false; tries := 0;
    while (Problem='') and not ok and (tries<RetryMax) do begin
      { Nach NAK/Timeout denselben Puffer und dieselbe Nummer senden.
        EOT durchlaeuft dieselbe Schleife (auch fuer NAK/EOT/ACK). }
      if ending then PutByte(EOT) else SendPacket(check);
      if Problem='' then begin
        { Ein langsames Laufwerk kann beim Start ein zweites 'C' im
          Eingang vorfinden. Nur ACK, NAK, CAN oder ein echtes Zeitlimit
          beenden das Warten; vereinzeltes Leitungsrauschen ueberlesen. }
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
  { CP/M 3 erlaubt den unmittelbaren Aufruf von CONST und CONIN.
    Das Wort bei 0001H verweist auf den WBOOT-Sprung (BIOS-Eintrag 1).
    Die naechsten beiden Eintraege folgen im Abstand von drei Bytes.
    Jeder kleine JP-Vektor im RAM laesst sich mit CALL aufrufen;
    das BIOS kehrt mit RET direkt in die Leseschleife zurueck. }
  warm := mem[1]+(mem[2] shl 8);
  StatGate.op := $C3; StatGate.vector := warm+3;
  InGate.op := $C3; InGate.vector := warm+6;
  { MBC2: CONST7 verschluckt jedes $FF als Leerkennung. CONST8 fragt
    zuerst den IOS-Status ab und laesst auch $FF als Nutzbyte durch.
    Der MBC2-Port von XMODEM ruft hierzu CNSTMD (BIOS-Basis+$5A).
    Das ist kein genormter CP/M-Einsprung! Nur den bekannten Treiber
    anhand seiner Sprungtabelle UND seiner kompletten Routine aufrufen.
    Die absolute Adresse des Modusbytes wird beim BIOS-Bau festgelegt.
    Quelle: MBC2 BIOSKRNL.ASM/LIS (CNSTMD), CHARIO.ASM (CONST7/8). }
  MBCFlagAddr := 0; slot := warm+$57; body := slot+9;
  if (mem[slot]=$C3) and (mem[slot+1]=lo(body)) and (mem[slot+2]=hi(body)) and
     (mem[slot+3]=$C3) and (mem[slot+4]=0) and (mem[slot+5]=0) and
     (mem[slot+6]=$C3) and (mem[slot+7]=0) and (mem[slot+8]=0) and
     (mem[body]=$F5) and (mem[body+1]=$3E) and (mem[body+2]=1) and
     (mem[body+3]=$32) and (mem[body+6]=$F1) and (mem[body+7]=$C9) then begin
    { PUSH AF / LD A,1 / LD (flag),A / POP AF / RET. Merken, ob
      zuvor bereits 8-Bit-Betrieb aktiv war. Auch bei Abbruch wird
      genau der bisherige Zustand wiederhergestellt. }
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
  { SOH ist gelesen. Jetzt auch ESC, CAN und NUL als Daten behandeln.
    Erst rechnen oder auf die Diskette schreiben, wenn der gesamte
    Rahmen im RAM liegt. Die bisherige Pascal-Schleife rief pro Byte
    zweimal BDOS 50 auf. Bei schnellen Bursts konnte der FIFO volllaufen. }
  need := 131; if CRCMode then need := 132;
  if ConsolePort then begin
    { Gap zaehlt kurze BIOS-Abfragen statt der langsameren IdleTicks.
      Der Leerlauf ist begrenzt, auch wenn mitten im Paket ein Byte fehlt. }
    { DE ist im Z80-Code ein vorzeichenloser 16-Bit-Zaehler.
      3000 shl 4 ergibt das Bitmuster fuer 48000 Leerlaufabfragen. }
    gap := PollsPerSec shl 4;
    inline(
    $21/RxFrame/             { begin: LD HL,RxFrame     ; naechste Schreibadresse }
    $3A/Need/                { LD A,(Need)       ; Anzahl Bytes hinter SOH }
    $47/                     { LD B,A }
    $ED/$5B/Gap/             { byte: LD DE,(Gap)       ; Timeout je erwartetem Zeichen }
    $C5/$D5/$E5/             { poll: PUSH BC,DE,HL     ; BIOS darf Arbeitsregister aendern }
    $CD/StatGate/            { CALL StatGate     ; BIOS CONST, Status in A }
    $B7/                     { OR A              ; Z=1: kein Zeichen }
    $28/$0C/                 { JR Z,idle }
    $CD/InGate/              { CALL InGate       ; BIOS CONIN, alle acht Bits in A }
    $E1/$D1/$C1/             { POP HL,DE,BC }
    $77/$23/                 { LD (HL),A / INC HL }
    $10/$E9/                 { DJNZ byte         ; B=0 genau beim kompletten Rahmen }
    $18/$08/                 { JR done }
    $E1/$D1/$C1/             { idle: POP HL,DE,BC }
    $1B/$7A/$B3/             { DEC DE / LD A,D / OR E }
    $20/$E3/                 { JR NZ,poll        ; bei Null fehlt der Rest des Rahmens }
    $78/$32/Missing)         { done: LD A,B / LD (Missing),A }
  end
  else begin
    { AUX kann eigene Port-Treiber benutzen; hier weiterhin GetByte. }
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
  { Vor einem NAK den Rest eines beschaedigten Pakets verwerfen,
    bis die Leitung etwa eine Sekunde ruhig war. Auch Dauerrauschen
    hat eine Obergrenze; ESC bleibt unabhaengig vom Datenstrom aktiv. }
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
  { EOT auch vor Block 1 ist erlaubt (leere Datei). Erst abschliessen
    und alle CP/M-Schreibpuffer leeren, dann den Erfolg bestaetigen. }
  CloseFile;
  if Problem='' then
    if Bdos(48,0)<>0 then Fail('Error flushing disk buffers.');
  if Problem='' then begin
    Saved := true; PutByte(ACK);
    if Problem='' then begin
      if not ConsolePort then begin
        AtPos(18,3); CSI('0K'); TextOut('File saved. Final acknowledgement sent.')
      end;
      { Ging das ACK verloren, wiederholt der Sender EOT nach seinem
        Antwort-Timeout. Noch ein solches Intervall auf AUX mithoeren.
        Nach dem gesicherten Abschluss beendet ESC nur die Nachwartezeit. }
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
  { request=-1: nur hoeren. ACK erst nach Schreiben UND Statusausgabe
    senden. So trifft der naechste Block nicht schon beim Zeichnen
    der Anzeige ein, selbst wenn die AUX-Hardware keinen FIFO hat. }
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
          { Ab dem ersten SOH ist die Trailerlaenge fest vereinbart,
            auch wenn genau dieser erste Versuch beschaedigt ist. }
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
              { ACK ging verloren: nochmals quittieren, nie doppelt
                schreiben. Endlose Duplikatfolgen ebenfalls begrenzen. }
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
        { Kurze Startintervalle erleichtern den Einstieg, wenn Tera Term
          das erste C noch vor dem Oeffnen des Dateidialogs erhalten hat.
          Dem Benutzer trotzdem rund 90 Sekunden fuer die Dateiwahl lassen. }
        if ((started and (tries>=RetryMax)) or
            ((not started) and (tries>=3*RetryMax))) and (Problem='') then
          Fail('Block '+Num(Seq)+': '+RetryReason)
      end
    end
  end
end;
