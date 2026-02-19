# RSHELL2 - Remote DOS Shell over UDP

A lightweight TSR (Terminate and Stay Resident) remote shell for MS-DOS. Runs as a background process, accepting commands over UDP from a Python client on the host. No TCP/IP dependency -- uses a custom minimal UDP/IP/ARP stack (~3KB) that talks directly to the packet driver.

## Features

- **TSR mode**: loads into memory (~37K resident), returns to DOS prompt. DOS remains fully usable while RSHELL2 listens in the background.
- **Custom network stack**: minimal UDP/IP/ARP implementation. No mTCP, no DHCP. Only needs the packet driver (like NE2000.COM).
- **Remote command execution**: run any DOS command from the host. Output is captured and sent back over UDP.
- **Built-in commands**: CD, drive change, file read, file delete -- executed instantly without spawning a subprocess.
- **Persistent working directory**: CD changes persist across commands.
- **Keepalive**: ping/pong heartbeat keeps the connection alive.
- **Command logging**: all commands logged to `C:\RSHELL2.LOG`.
- **Command timeout**: long-running commands time out after ~200 seconds.
- **CP437 support**: client decodes DOS character set for correct display.
- **Key injection**: send individual keystrokes to DOS, including function keys, arrow keys, Alt/Ctrl combos. Interact with programs like EDIT.EXE remotely.
- **Screen capture**: capture text-mode VRAM (80x25, 4000 bytes) for visual programs.
- **File transfer**: upload and download files over UDP. Reliable chunked protocol with pacing.

## Architecture

```
Linux Host (10.0.2.2)                DOS VM (10.0.2.15)
+---------------------------+        +-----------------------------+
|                           |        | NE2000.COM (pkt driver)     |
| rshell2-client.py  <--- UDP:8888 ---> RSHELL2.EXE (TSR)        |
|   sends CMD packets       |        |   INT 1Ch: poll rx (6 Hz)  |
|   receives CMD_OUT/DONE   |        |   INT 28h: dispatch cmds   |
|                           |        |   keystroke injection for   |
|                           |        |   external commands         |
+---------------------------+        +-----------------------------+
```

**How commands execute:**

1. Client sends a `CMD` packet over UDP.
2. Timer ISR (INT 1Ch, ~6 Hz) polls the packet driver and queues the command.
3. DOS idle ISR (INT 28h) fires when COMMAND.COM waits for keyboard input:
   - **Built-in commands** (CD, !cat, etc.) execute directly via file I/O.
   - **External commands** (DIR, VER, WCC, etc.) are written to `C:\RSHCMD.BAT`, then keystrokes are injected into the BIOS keyboard buffer. COMMAND.COM reads them naturally and runs the BAT. Output is redirected to `C:\CMDOUT.TMP`. A done marker (`C:\RSHDONE.TMP`) signals completion.
4. Output is read from the temp file and sent back as `CMD_OUT` packets, followed by `CMD_DONE`.

## Files

| File | Description |
|------|-------------|
| `rshell2.c` | Main TSR: ISR hooks, command dispatch, keystroke injection |
| `miniudp.c/h` | Minimal UDP/IP/ARP stack (sends/receives raw Ethernet frames) |
| `pktdrv.c/h` | Crynwr packet driver interface (INT 0x60) |
| `pktcb.asm` | ASM packet driver receive callback (returns ES:DI to rx buffer) |
| `protocol.h` | Packet types and header definitions |
| `rshell2-client.py` | Python 3 client: interactive mode + CLI modes (`--cmd`, `--put`, `--get`) |
| `rdeploy.sh` | Shell script: upload, compile, download in one step |
| `build.sh` | Cross-compile from Linux using Open Watcom 2.0 |
| `DOSBUILD.BAT` | Native DOS build script (runs inside DOS) |

## Quick Start

### Prerequisites

- QEMU with MS-DOS 6.22 and NE2000 NIC emulation
- Crynwr NE2000 packet driver loaded at INT 0x60
- Open Watcom C/C++ installed (on host for cross-compile, or in DOS at `C:\DEVEL\WATCOMC`)
- Python 3 on the host

### 1. Build

**Cross-compile from Linux** (recommended for first build):

```bash
bash tools/rshell2/build.sh
# Output: /tmp/rshell2_build/RSHELL2.EXE
```

Requires Open Watcom 2.0 Linux at `~/watcom/`.

**Native DOS build** (from within DOS or via rshell2 remote):

```
CD C:\PRJ\RSHELL2
DOSBUILD
```

### 2. Deploy to DOS

**First time** (RSHELL2 not yet running — use mcopy):

```bash
pkill qemu-system; sleep 2
export MTOOLSRC=/tmp/mtoolsrc
mcopy -o /tmp/rshell2_build/RSHELL2.EXE d:/
bash runq.sh &
```

**Subsequent builds** (RSHELL2 already running — use the client):

```bash
bash tools/rshell2/rdeploy.sh
```

### 3. Run in DOS

```
C:\> NET
C:\> RSHELL2
RSHELL2 resident. Listening on UDP 8888.
DOS prompt is available. Reboot to unload.
C:\>
```

The DOS prompt returns immediately. RSHELL2 runs in the background.

### 4. Connect from Host

```bash
python3 tools/rshell2/rshell2-client.py
```

```
Connecting to localhost:8888...
Connected: RSHELL2
Type commands. Use "exit" to disconnect, Ctrl-C to quit.

DOS> VER

MS-DOS Version 6.22
DOS> DIR C:\DEVEL
 Volume in drive C is D_DEV
 Directory of C:\DEVEL
...
DOS> CD C:\PRJ\RSHELL2
C:\PRJ\RSHELL2
DOS> DOSBUILD
=== Assembling PKTCB.ASM ===
...
=== BUILD OK ===
DOS> exit
Bye.
```

Client options:

```
--host HOST              Target host (default: localhost)
--port PORT              Target port (default: 8888)
--timeout SEC            Connection timeout (default: 5.0)
--cmd "COMMAND"          Run a single command and exit
--put LOCAL REMOTE       Upload a file and exit
--get REMOTE LOCAL       Download a file and exit
--screen LOCAL_PATH      Capture screen VRAM (4000 bytes) and exit
--key KEYSPEC            Send key(s) and exit (e.g. "hello", "enter", "alt+f2")
--cmd-timeout SEC        Timeout for --cmd (default: 240.0)
```

### CLI Mode Examples

```bash
# Run a single command
python3 tools/rshell2/rshell2-client.py --cmd "VER"

# Upload a file
python3 tools/rshell2/rshell2-client.py --put hello.c 'C:\HELLO.C'

# Download a file
python3 tools/rshell2/rshell2-client.py --get 'C:\HELLO.EXE' ./hello.exe

# Long-running command
python3 tools/rshell2/rshell2-client.py --cmd "DOSBUILD" --cmd-timeout 240

# Capture screen
python3 tools/rshell2/rshell2-client.py --screen /tmp/vram.bin

# Send keystrokes (type text)
python3 tools/rshell2/rshell2-client.py --key "dir"
python3 tools/rshell2/rshell2-client.py --key enter

# Send key combos (interact with EDIT.EXE)
python3 tools/rshell2/rshell2-client.py --key "alt+f"
python3 tools/rshell2/rshell2-client.py --key "f1"
python3 tools/rshell2/rshell2-client.py --key "ctrl+c"
```

### Automated Deploy (rdeploy.sh)

Upload all source files, compile, and download the built EXE in one step:

```bash
bash tools/rshell2/rdeploy.sh
```

Custom source dir, remote dir, and output path:

```bash
bash tools/rshell2/rdeploy.sh ./my_src 'C:\MY\DIR' ./output.exe
```

Custom host/port via environment:

```bash
RSHELL2_HOST=10.0.2.15 RSHELL2_PORT=8888 bash tools/rshell2/rdeploy.sh
```

## Commands

### Built-in (instant, no subprocess)

| Command | Description |
|---------|-------------|
| `CD <path>` | Change directory. `CD` alone prints current directory. |
| `D:` | Change drive (e.g. `C:`, `D:`) |
| `!cat <file>` | Print file contents |
| `!del <file>` | Delete a file |
| `!get <remote> [local]` | Download file from DOS to host |
| `!put <local> [remote]` | Upload file from host to DOS |
| `!screen [local_path]` | Capture screen VRAM to host (default: `/tmp/vram.bin`) |
| `!key <spec>` | Send keystrokes to DOS (client-side, see below) |
| `!help` | List built-in commands |
| `exit` / `quit` | Disconnect client |

### External (runs via COMMAND.COM)

Any command not recognized as a built-in is executed as an external command. This includes DOS commands (DIR, VER, TYPE, MEM), executables (.EXE, .COM), and batch files (.BAT).

External commands run via `COMMAND /C <cmd> > C:\CMDOUT.TMP` inside a wrapper BAT file. The output is captured and sent back to the client.

### Key Injection (`!key`)

Send individual keystrokes to DOS for interacting with programs like EDIT.EXE, menus, and other interactive software. Keys are injected into the BIOS keyboard buffer via `INT 16h AH=05h`.

```
DOS> !key hello          # types "hello" (5 keystrokes with correct scancodes)
DOS> !key enter          # sends Enter
DOS> !key alt+f          # opens File menu in EDIT.EXE
DOS> !key f1             # sends F1
DOS> !key ctrl+c         # sends Ctrl+C
DOS> !key esc            # sends Escape
DOS> !key up             # sends arrow up
```

Supported named keys: `enter`, `esc`, `tab`, `backspace`, `space`, `f1`-`f10`, `up`, `down`, `left`, `right`, `home`, `end`, `pgup`, `pgdn`, `ins`, `del`.

Combos: `alt+a`-`alt+z`, `alt+f1`-`alt+f10`, `ctrl+a`-`ctrl+z`.

Plain text sends each character with its correct AT keyboard scancode.

### Screen Capture (`!screen`)

Captures the DOS text-mode screen (80x25, 4000 bytes from VGA VRAM at `0xB800:0`). Each cell is 2 bytes: character + attribute.

```
DOS> !screen /tmp/vram.bin       # save to file
```

Use with `tools/vram/vram2png.c` to render as a PNG image, or `vram2ansi.c` for terminal display.

## Network Configuration

| Parameter | Value |
|-----------|-------|
| Guest IP | 10.0.2.15 (hardcoded) |
| Gateway/Host IP | 10.0.2.2 (hardcoded) |
| UDP Port | 8888 |
| Packet driver INT | 0x60 |
| NE2000 I/O base | 0x320 |
| NE2000 IRQ | 10 |

These are QEMU user-mode networking defaults. For different network configurations, modify the constants in `miniudp.c` and `protocol.h`.

## Protocol

Binary UDP protocol with 4-byte header:

```
Offset  Size  Field
0       1     type    Packet type
1       1     seq     Sequence number
2       2     len     Payload length (little-endian)
```

| Type | Value | Direction | Description |
|------|-------|-----------|-------------|
| KEY | 0x03 | client -> server | Keystroke: 2 bytes (ascii, scancode) |
| CMD | 0x04 | client -> server | Command string (null-terminated) |
| CMD_OUT | 0x05 | server -> client | Command output chunk (up to 1400 bytes) |
| CMD_DONE | 0x06 | server -> client | Command completed (2-byte exit code) |
| PING | 0x07 | client -> server | Keepalive request |
| PONG | 0x08 | server -> client | Keepalive response |
| HELLO | 0x09 | client -> server | Connection request (resets server state) |
| WELCOME | 0x0A | server -> client | Connection accepted |
| FILE_DATA | 0x0B | bidirectional | File data chunk (up to 1400 bytes) |
| FILE_END | 0x0C | bidirectional | File transfer complete |

## Building for Native DOS

Upload source files and compile inside DOS using the client:

```bash
# Upload all source files
for f in rshell2.c pktdrv.c pktdrv.h miniudp.c miniudp.h protocol.h pktcb.asm DOSBUILD.BAT; do
    python3 tools/rshell2/rshell2-client.py --put "tools/rshell2/$f" "C:\\PRJ\\RSHELL2\\$(echo $f | tr 'a-z' 'A-Z')"
done

# Compile
python3 tools/rshell2/rshell2-client.py --cmd "CD C:\\PRJ\\RSHELL2"
python3 tools/rshell2/rshell2-client.py --cmd "DOSBUILD" --cmd-timeout 240

# Download the built EXE
python3 tools/rshell2/rshell2-client.py --get "C:\\PRJ\\RSHELL2\\RSHELL2.EXE" /tmp/rshell2.exe
```

Or use `rdeploy.sh` which does all of the above in one step:

```bash
bash tools/rshell2/rdeploy.sh
```

Build takes ~7 seconds. Uses WASM for assembly, WCC for C compilation, and WLINK with a response file (`@WL.LNK`) to avoid memory issues with DOS4GW.

## Limitations

- **No unload**: reboot to remove RSHELL2 from memory.
- **Single client**: only one client connection at a time.
- **No stderr capture**: DOS doesn't support `2>&1`. Compiler errors go to the screen, not back to the client.
- **Commands run at idle**: external commands execute only when COMMAND.COM is at the prompt (INT 28h). If DOS is busy running another program, commands queue until it finishes.
- **UDP (unreliable)**: packets can theoretically be lost. In practice, QEMU loopback networking is reliable.
- **200-second timeout**: commands running longer than ~200 seconds are killed.
- **Hardcoded network config**: IP addresses and port are compile-time constants.

## Future Improvements

- Add IP or discoverable hostname configuration (currently hardcoded).
- Implement a more robust file transfer protocol with acknowledgments and retries.
- Support multiple concurrent clients with session management.
- Capture stderr output from external commands.