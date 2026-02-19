# RSHELL2 Remote Development Workflow

How to use RSHELL2's `!put`, `!get`, and remote command execution to develop DOS programs without stopping QEMU.

## Prerequisites

- QEMU running MS-DOS 6.22 with NE2000 NIC
- Packet driver loaded (`NET.BAT`)
- RSHELL2 TSR resident in DOS
- Python 3 on the host

## 1. Connect

```bash
python3 tools/rshell2/rshell2-client.py
```

```
Connecting to localhost:8888...
Connected: RSHELL2
Type commands. Use "exit" to disconnect, Ctrl-C to quit.
```

## 2. Upload Source Files

Use `!put <local_path> <remote_path>` to transfer files from host to DOS:

```
DOS> !put tools/rshell2/rshell2.c C:\PRJ\RSHELL2\RSHELL2.C
Uploaded 19189 bytes

DOS> !put tools/rshell2/miniudp.c C:\PRJ\RSHELL2\MINIUDP.C
Uploaded 5603 bytes
```

## 3. Compile

```
DOS> CD C:\PRJ\RSHELL2
C:\PRJ\RSHELL2

DOS> DOSBUILD
=== Assembling PKTCB.ASM ===
PKTCB.ASM: 77 lines, 0 warnings, 0 errors
=== Compiling PKTDRV.C ===
=== Compiling MINIUDP.C ===
=== Compiling RSHELL2.C ===
=== Linking RSHELL2.EXE ===
=== BUILD OK ===
```

Build takes ~7 seconds.

## 4. Download the Binary

Use `!get <remote_path> <local_path>` to retrieve the compiled EXE:

```
DOS> !get C:\PRJ\RSHELL2\RSHELL2.EXE ./rshell2_dos_built.exe
Downloaded 20672 bytes to ./rshell2_dos_built.exe
```

## Scripted Workflow (rdeploy.sh)

Use `rdeploy.sh` to automate the full upload-compile-download cycle:

```bash
bash tools/rshell2/rdeploy.sh
```

Output:

```
=== Uploading source files ===
  rshell2.c -> C:\PRJ\RSHELL2\RSHELL2.C ... OK
  miniudp.c -> C:\PRJ\RSHELL2\MINIUDP.C ... OK
  miniudp.h -> C:\PRJ\RSHELL2\MINIUDP.H ... OK
  protocol.h -> C:\PRJ\RSHELL2\PROTOCOL.H ... OK
  pktdrv.c -> C:\PRJ\RSHELL2\PKTDRV.C ... OK
  pktdrv.h -> C:\PRJ\RSHELL2\PKTDRV.H ... OK
  pktcb.asm -> C:\PRJ\RSHELL2\PKTCB.ASM ... OK
  DOSBUILD.BAT -> C:\PRJ\RSHELL2\DOSBUILD.BAT ... OK
=== Compiling ===
=== BUILD OK ===
=== Downloading EXE ===
Downloaded 20672 bytes to /tmp/rshell2.exe
=== Done: /tmp/rshell2.exe ===
```

### Options

```bash
# Custom source dir, remote dir, and output path
bash tools/rshell2/rdeploy.sh ./my_src 'C:\MY\DIR' ./output.exe

# Custom host/port via environment
RSHELL2_HOST=10.0.2.15 RSHELL2_PORT=8888 bash tools/rshell2/rdeploy.sh
```

### CLI Modes

The client also supports one-shot commands for custom scripts:

```bash
# Run a single DOS command
python3 tools/rshell2/rshell2-client.py --cmd "VER"

# Upload a file
python3 tools/rshell2/rshell2-client.py --put hello.c 'C:\HELLO.C'

# Download a file
python3 tools/rshell2/rshell2-client.py --get 'C:\HELLO.EXE' ./hello.exe

# Long-running command with custom timeout
python3 tools/rshell2/rshell2-client.py --cmd "DOSBUILD" --cmd-timeout 240
```

## Edit-Compile-Test Cycle

The typical development loop:

1. **Edit** source on the host (Linux)
2. **Deploy** with `bash tools/rshell2/rdeploy.sh`
3. **Test** — reboot DOS to load the new RSHELL2.EXE (TSR cannot be unloaded)

For quick iteration on non-TSR programs, skip the reboot — just run the EXE directly:

```bash
python3 tools/rshell2/rshell2-client.py --put hello.c 'C:\HELLO.C'
python3 tools/rshell2/rshell2-client.py --cmd "WCL -fe=C:\HELLO.EXE C:\HELLO.C"
python3 tools/rshell2/rshell2-client.py --cmd "C:\HELLO.EXE"
```

## Command Reference

| Command | Description |
|---------|-------------|
| `!put <local> <remote>` | Upload file from host to DOS |
| `!get <remote> [local]` | Download file from DOS to host |
| `!cat <file>` | View file contents |
| `!del <file>` | Delete a file |
| `CD <path>` | Change directory |
| `!help` | List all built-in commands |
| Any other command | Runs via COMMAND.COM (DIR, VER, WCC, etc.) |

## Notes

- **Upload pacing**: files transfer at ~9.6 KB/s (50ms per 480-byte chunk). A 20KB source file takes ~2 seconds.
- **Download speed**: limited by BIOS timer tick (~18 KB/s). 20KB downloads in ~1 second.
- **Build time**: full DOSBUILD (asm + 3 C files + link) takes ~7 seconds.
- **No QEMU restart**: the entire edit-upload-compile-download cycle runs without touching QEMU.
- **Compiler errors**: go to the DOS screen, not to the rshell2 output (DOS doesn't support stderr redirect). Use `screenshot.sh` or VNC to check for errors if the build fails.
