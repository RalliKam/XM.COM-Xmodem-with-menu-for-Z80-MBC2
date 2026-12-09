{ Dateizugriff. BDOS 26 stellt die DMA-Adresse ein. DMA bezeichnet
  hier den 128-Byte-Uebergabepuffer zwischen Anwendung und BDOS.
  Directory und Nutzdaten verwenden denselben globalen Puffer, aber
  zu verschiedenen Zeiten. Kein Zeiger zeigt auf lokale Stackdaten. }
procedure MakeFCB(var f: FCBType; s: NameStr);
var i,p: integer;
begin
  { Byte 0 = 0: aktuelles Laufwerk. 1..8 Name, 9..11 Typ, mit
    Leerzeichen aufgefuellt, ohne Punkt. 12=EX, 14=S2, 15=RC,
    16..31 Blockbelegung, 32=CR, 33..35 Random-Record-Nummer.
    Bei Open, Make und Search von logischem Extent 0 ausgehen. }
  FillChar(f,SizeOf(f),0); FillChar(f[1],11,32);
  { 0 waehlt das aktuelle Laufwerk, ein explizites Praefix A:..P:
    liefert 1..16. Auch beim Loeschen einer Teildatei beibehalten. }
  f[0] := FileDrive; p := 1;
  for i := 1 to length(s) do
    if s[i] = '.' then p := 9
    else begin f[p] := ord(s[i]); p := p+1 end
end;

function DirName(slot: integer): NameStr;
var i,base: integer;
    s: NameStr;
    c: char;
begin
  { A=0..3 lokalisiert einen von vier 32-Byte-Eintraegen in der DMA.
    Bit 7 der Namens-/Typbytes traegt Attribute (u.a. RO und SYS). }
  base := 32*slot; s := '';
  for i := 1 to 11 do begin
    c := chr(DataBuf[base+i] and $7F);
    if (i = 9) and (c <> ' ') then s := s+'.';
    if c <> ' ' then s := s+c
  end;
  DirName := s
end;

procedure PickFile;
var f: FCBType;
    names: array[0..47] of NameStr;
    pg,posn,lastpg,lastpos,i,rc,p,j,oldpg,oldpos: integer;
    k: char;
  procedure LoadPage;
  begin
    { Beim ersten Durchlauf das ganze Verzeichnis zaehlen. Es bleiben
      nur 48 Namen im RAM. Beim Blaettern die gewuenschte Seite neu
      einlesen. Zwei kleine Zaehler ersetzen einen grossen Dateiindex. }
    MakeFCB(f,'????????.???'); Bdos(26,addr(DataBuf));
    p := 0; j := 0; lastpg := -1; lastpos := -1;
    rc := BdosHL(17,addr(f));
    while (rc >= 0) and (rc <= 3) do begin
      { EX=0 im Such-FCB: BDOS sucht die erste logische Ausdehnung.
        Die rohe EX-Nummer im Eintrag kann bei EXM>0 groesser sein.
        Nicht erneut auf rohes EX=0 filtern. DR=0 beschraenkt die
        Standardsuche auf den aktuellen User, einschliesslich SYS. }
      { EX hat nur fuenf Zaehlerbits. S2 enthaelt die hoeheren Bits.
        Nach jeweils 512 KiB kann der niedrige EX-Wert erneut passen. }
      if (DataBuf[rc*32+14] and $3F)=0 then begin
        if p = pg then names[j] := DirName(rc);
        lastpg := p; lastpos := j;
        j := j+1;
        if j = PageSize then begin j := 0; p := p+1 end
      end;
      rc := BdosHL(18,addr(f))
    end;
    { CP/M 3 spiegelt A in L. Nur H=0,L=$FF ist normales Suchende. }
    if rc <> 255 then Fail('Cannot read the directory.')
  end;
  procedure Cell(n: integer; selected: boolean);
  var s: NameStr;
  begin
    AtPos(6+n div Cols,4+(n mod Cols)*18);
    if selected then CSI('7m');
    s := names[n]; while length(s) < 12 do s := s+' ';
    TextOut(s); if selected then CSI('0m')
  end;
  procedure Page;
  var limit: integer;
  begin
    Heading('Send  /  Select a file');
    AtPos(4,4); TextOut('Page '+Num(pg+1)+' / '+Num(lastpg+1));
    limit := PageSize-1; if pg = lastpg then limit := lastpos;
    for i := 0 to limit do Cell(i,i=posn);
    AtPos(20,4); TextOut('Arrow keys to select     RETURN to send     ESC to go back')
  end;
begin
  pg := 0; posn := 0; LoadPage;
  if Problem <> '' then Notice(Problem)
  else if lastpg < 0 then Notice('No files in this user area.')
  else begin
    Page;
    repeat
      oldpg := pg; oldpos := posn; k := NavKey;
      case k of
        'A': posn := posn-Cols;
        'B': posn := posn+Cols;
        'C': posn := posn+1;
        'D': posn := posn-1
      end;
      if posn < 0 then
        if pg > 0 then begin pg := pg-1; posn := posn+PageSize end
        else posn := oldpos;
      if posn >= PageSize then
        if pg < lastpg then begin pg := pg+1; posn := posn-PageSize end
        else posn := oldpos;
      if (pg = lastpg) and (posn > lastpos) then posn := lastpos;
      if pg <> oldpg then begin
        LoadPage;
        if Problem = '' then Page
      end
      else if posn <> oldpos then begin Cell(oldpos,false); Cell(posn,true) end
    until (k = #13) or (k = #27) or (Problem <> '');
    if Problem <> '' then Notice(Problem)
    else if k = #13 then FileTitle := names[posn]
  end
end;

procedure InputName;
var s: NameStr;
    k: char;
    dot: integer;
begin
  Heading('Receive  /  Destination file');
  AtPos(5,3); TextOut('Enter a new 8.3 filename, e.g. SAMPLE.BIN');
  AtPos(6,3); TextOut('Use letters, digits, - or _. Existing files are protected.');
  AtPos(8,3); TextOut('File:  ');
  AtPos(11,3); TextOut('RETURN to receive     ESC to go back'); s := '';
  repeat
    AtPos(8,10); TextOut(s+' '); AtPos(8,10+length(s));
    k := upcase(Key); dot := pos('.',s);
    if k in [#8,#127] then begin
      if length(s)>0 then delete(s,length(s),1)
    end
    else if (k='.') and (dot=0) and (s<>'') then s := s+'.'
    else if k in ['A'..'Z','0'..'9','-','_'] then
      if ((dot=0) and (length(s)<8)) or
         ((dot>0) and (length(s)-dot<3)) then s := s+k
  until (k=#27) or ((k=#13) and (s<>'') and (dot<>length(s)));
  if k=#13 then FileTitle := s
end;

procedure ChangeDrive;
var k: char;
    old: integer;
begin
  Heading('Change drive'); AtPos(5,3);
  TextOut('Enter a drive letter from A to P, or press ESC to go back.');
  repeat k := upcase(Key) until (k=#27) or (k in ['A'..'P']);
  if k<>#27 then begin
    old := Bdos(25);
    { BDOS 14 nimmt E=0 fuer A bis 15 fuer P; A=255 meldet Fehler. }
    if Bdos(14,ord(k)-65)<>0 then begin
      Bdos(14,old); Notice('Drive unavailable.')
    end
  end
end;

procedure PrepareFile;
var rc: integer;
begin
  MakeFCB(DiskFCB,FileTitle); Bdos(26,addr(DataBuf));
  if Sending then begin
    { BDOS 35 liefert die Recordzahl im 24-Bit-Feld r0,r1,r2.
      Vor dem Multiplizieren in Real rechnen, auch bei vollen 8 MiB. }
    if Bdos(35,addr(DiskFCB))<>0 then Fail('Cannot read the source file size.')
    else begin
      Total := DiskFCB[33]+256.0*DiskFCB[34]+65536.0*DiskFCB[35];
      FillChar(DataBuf,SizeOf(DataBuf),0);
      if Bdos(15,addr(DiskFCB))=255 then Fail('Cannot open the source file.')
      else begin DiskFCB[32] := 0; FileOpen := true end
    end
  end
  else begin
    { Nur nach einem normalen "nicht gefunden" darf Make folgen.
      BDOS 22 auf CP/M 3 prueft selbst noch einmal auf Namenskonflikt. }
    rc := BdosHL(17,addr(DiskFCB));
    if (rc>=0) and (rc<=3) then Fail('Destination file already exists.')
    else if rc<>255 then Fail('Cannot read the destination directory.')
    else if Bdos(22,addr(DiskFCB))=255 then Fail('Cannot create the destination file.')
    else begin FileOpen := true; Created := true end
  end
end;

procedure CloseFile;
begin
  if FileOpen then begin
    { BDOS 16 schreibt bei der Zieldatei die Extent-/Laengendaten. }
    FileOpen := false;
    if Bdos(16,addr(DiskFCB))=255 then Fail('Cannot close the file.')
  end
end;

procedure FinishFile;
begin
  CloseFile;
  if Created and not Saved then begin
    { Nur die in diesem Lauf neu angelegte Datei loeschen. Ein frischer
      FCB verhindert, dass Rueckgabebits aus Close als Attribute wirken. }
    MakeFCB(DiskFCB,FileTitle);
    if Bdos(19,addr(DiskFCB))=255 then
      Extra := 'Check the incomplete file '+FileTitle+' on disk.'
  end;
  Bdos(26,$80)
end;
