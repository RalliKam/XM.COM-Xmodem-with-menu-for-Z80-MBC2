{ (C) Ralf Kammel 2026
  SPDX-License-Identifier: MIT

  Disk access. BDOS 26 sets the DMA address, which points to the 128-byte
  buffer shared by the program and BDOS. Directory searches and file data
  use the same global buffer at different times. This keeps the DMA address
  valid after a routine returns. }
procedure MakeFCB(var f: FCBType; s: NameStr);
var i,p: integer;
begin
  { FCB layout: byte 0 selects the drive (0 = current). Bytes 1..8 hold the
    name and 9..11 the type, space-padded without a dot. Byte 12 is EX, 14
    is S2, 15 is RC and 16..31 hold the block allocation map. Byte 32 is CR
    and 33..35 hold the random record number. Open, Make and Search start
    at logical extent 0. }
  FillChar(f,SizeOf(f),0); FillChar(f[1],11,32);
  { Use 0 for the current drive and 1..16 for an explicit A:..P: prefix.
    Keep the drive selection when deleting a partial file. }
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
  { A=0..3 selects one of four 32-byte entries in the DMA buffer. Bit 7 of
    the name and type bytes holds file attributes, including RO and SYS. }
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
    { Count the whole directory on the first pass, keeping only 48 names in
      RAM. Read the requested page again when scrolling. Two small counters
      replace an in-memory index of all files. }
    MakeFCB(f,'????????.???'); Bdos(26,addr(DataBuf));
    p := 0; j := 0; lastpg := -1; lastpos := -1;
    rc := BdosHL(17,addr(f));
    while (rc >= 0) and (rc <= 3) do begin
      { EX=0 in the search FCB asks BDOS for the first logical extent. With
        EXM>0, the raw EX in the entry may be larger, so filtering for raw
        EX=0 would miss files. DR=0 searches the current user area and
        includes SYS files. }
      { EX holds only the low five extent bits. S2 holds the high bits. The
        low EX can match again every 512 KiB. }
      if (DataBuf[rc*32+14] and $3F)=0 then begin
        if p = pg then names[j] := DirName(rc);
        lastpg := p; lastpos := j;
        j := j+1;
        if j = PageSize then begin j := 0; p := p+1 end
      end;
      rc := BdosHL(18,addr(f))
    end;
    { CP/M 3 mirrors A in L. Only H=0 with L=$FF means a normal end of
      search. }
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
    { BDOS 14 takes the drive in E (0 for A through 15 for P). A=255
      signals an error. }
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
    { BDOS 35 returns the record count in the 24-bit field r0,r1,r2.
      Convert to Real before multiplying so the calculation also works for
      a full 8 MiB file. }
    if Bdos(35,addr(DiskFCB))<>0 then Fail('Cannot read the source file size.')
    else begin
      Total := DiskFCB[33]+256.0*DiskFCB[34]+65536.0*DiskFCB[35];
      FillChar(DataBuf,SizeOf(DataBuf),0);
      if Bdos(15,addr(DiskFCB))=255 then Fail('Cannot open the source file.')
      else begin DiskFCB[32] := 0; FileOpen := true end
    end
  end
  else begin
    { Call Make only after a normal "file not found" result. On CP/M 3,
      BDOS 22 checks for a name conflict again. }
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
    { BDOS 16 writes the destination file's extent and length information. }
    FileOpen := false;
    if Bdos(16,addr(DiskFCB))=255 then Fail('Cannot close the file.')
  end
end;

procedure FinishFile;
begin
  CloseFile;
  if Created and not Saved then begin
    { Delete only the file created by this transfer. Use a fresh FCB so
      bits returned by Close cannot act as file attributes. }
    MakeFCB(DiskFCB,FileTitle);
    if Bdos(19,addr(DiskFCB))=255 then
      Extra := 'Check the incomplete file '+FileTitle+' on disk.'
  end;
  Bdos(26,$80)
end;
