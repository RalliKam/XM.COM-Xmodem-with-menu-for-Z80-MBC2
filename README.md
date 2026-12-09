# XM.COM-Xmodem-with-menu-for-Z80-MBC2
# XM for CP/M 3

XM is a file transfer utility written in Turbo Pascal 3.0 for Z80 computers running CP/M 3. It sends and receives files using 128-byte XMODEM blocks with CRC-16 or checksum verification. Its VT100 menu includes an arrow-key file picker and protects existing files from being overwritten.

<img width="788" height="407" alt="grafik" src="https://github.com/user-attachments/assets/dcae04b2-0fd7-44d1-b147-49638dc032fe" />

Run `XM` to open the menu. Transfers use the console port (`/X0`) by default, so a single serial cable handles both terminal input and file transfers. Use `/X1` for a separate AUX port.

| CP/M command | Action |
| --- | --- |
| `XM DEMO.BIN /R` | Receive DEMO.BIN on CP/M |
| `XM DEMO.BIN /S` | Send DEMO.BIN from CP/M |

Tested in both directions on a **10 MHz Z80-MBC2 at 115200 baud** with Tera Term.
XM.COM Xmodem with menu for Z80-MBC2 
