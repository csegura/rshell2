#!/usr/bin/env python3
"""RSHELL2 Client - Line-oriented remote shell over UDP (no curses)."""

import argparse
import readline
import socket
import struct
import sys
import threading
import time

PKT_KEY        = 0x03
PKT_CMD        = 0x04
PKT_CMD_OUT    = 0x05
PKT_CMD_DONE   = 0x06
PKT_PING       = 0x07
PKT_PONG       = 0x08
PKT_HELLO      = 0x09
PKT_WELCOME    = 0x0A
PKT_FILE_DATA  = 0x0B
PKT_FILE_END   = 0x0C

# ASCII char → scancode lookup
CHAR_SCANCODE = {}
_row1 = "1234567890-="
_scan1 = [0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C,0x0D]
for _c, _s in zip(_row1, _scan1):
    CHAR_SCANCODE[_c] = _s
_row2 = "qwertyuiop[]"
_scan2 = [0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1A,0x1B]
for _c, _s in zip(_row2, _scan2):
    CHAR_SCANCODE[_c] = _s
    CHAR_SCANCODE[_c.upper()] = _s
_row3 = "asdfghjkl;'"
_scan3 = [0x1E,0x1F,0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x28]
for _c, _s in zip(_row3, _scan3):
    CHAR_SCANCODE[_c] = _s
    if _c.isalpha():
        CHAR_SCANCODE[_c.upper()] = _s
_row4 = "zxcvbnm,./"
_scan4 = [0x2C,0x2D,0x2E,0x2F,0x30,0x31,0x32,0x33,0x34,0x35]
for _c, _s in zip(_row4, _scan4):
    CHAR_SCANCODE[_c] = _s
    if _c.isalpha():
        CHAR_SCANCODE[_c.upper()] = _s
CHAR_SCANCODE[' '] = 0x39
CHAR_SCANCODE['`'] = 0x29
CHAR_SCANCODE['\\'] = 0x2B
_shifted = {'!':'1','@':'2','#':'3','$':'4','%':'5','^':'6','&':'7',
            '*':'8','(':'9',')':'0','_':'-','+':'=','{':'[','}':']',
            '|':'\\',':':';','"':"'",'<':',','>':'.','?':'/','~':'`'}
for _sh, _base in _shifted.items():
    CHAR_SCANCODE[_sh] = CHAR_SCANCODE.get(_base, 0)

# Named special keys: name → (ascii, scancode)
NAMED_KEYS = {
    'enter': (0x0D, 0x1C), 'return': (0x0D, 0x1C),
    'esc': (0x1B, 0x01), 'escape': (0x1B, 0x01),
    'tab': (0x09, 0x0F),
    'backspace': (0x08, 0x0E), 'bs': (0x08, 0x0E),
    'space': (0x20, 0x39),
    'up': (0x00, 0x48), 'down': (0x00, 0x50),
    'left': (0x00, 0x4B), 'right': (0x00, 0x4D),
    'home': (0x00, 0x47), 'end': (0x00, 0x4F),
    'pgup': (0x00, 0x49), 'pgdn': (0x00, 0x51),
    'ins': (0x00, 0x52), 'del': (0x00, 0x53),
    'f1': (0x00, 0x3B), 'f2': (0x00, 0x3C), 'f3': (0x00, 0x3D),
    'f4': (0x00, 0x3E), 'f5': (0x00, 0x3F), 'f6': (0x00, 0x40),
    'f7': (0x00, 0x41), 'f8': (0x00, 0x42), 'f9': (0x00, 0x43),
    'f10': (0x00, 0x44),
}

# Alt+letter scancodes (BIOS)
_ALT_LETTER_SCAN = {
    'a':0x1E,'b':0x30,'c':0x2E,'d':0x20,'e':0x12,'f':0x21,'g':0x22,
    'h':0x23,'i':0x17,'j':0x24,'k':0x25,'l':0x26,'m':0x32,'n':0x31,
    'o':0x18,'p':0x19,'q':0x10,'r':0x13,'s':0x1F,'t':0x14,'u':0x16,
    'v':0x2F,'w':0x11,'x':0x2D,'y':0x15,'z':0x2C,
}
# Alt+F1..F10
for _i in range(1, 11):
    NAMED_KEYS[f'alt+f{_i}'] = (0x00, 0x67 + _i)
# Alt+letter
for _ch, _sc in _ALT_LETTER_SCAN.items():
    NAMED_KEYS[f'alt+{_ch}'] = (0x00, _sc)
# Ctrl+letter
for _ch in 'abcdefghijklmnopqrstuvwxyz':
    _ascii = ord(_ch) - ord('a') + 1
    _sc = CHAR_SCANCODE.get(_ch, 0)
    NAMED_KEYS[f'ctrl+{_ch}'] = (_ascii, _sc)


def parse_key_spec(spec):
    """Parse a key specification into list of (ascii, scancode) tuples."""
    s = spec.lower().strip()
    if s in NAMED_KEYS:
        return [NAMED_KEYS[s]]
    keys = []
    for ch in spec:
        sc = CHAR_SCANCODE.get(ch, 0)
        keys.append((ord(ch), sc))
    return keys

HDR_FMT = '<BBH'
HDR_SIZE = struct.calcsize(HDR_FMT)

# CP437 decode table
_EXT = (
    '\u00C7\u00FC\u00E9\u00E2\u00E4\u00E0\u00E5\u00E7'
    '\u00EA\u00EB\u00E8\u00EF\u00EE\u00EC\u00C4\u00C5'
    '\u00C9\u00E6\u00C6\u00F4\u00F6\u00F2\u00FB\u00F9'
    '\u00FF\u00D6\u00DC\u00A2\u00A3\u00A5\u20A7\u0192'
    '\u00E1\u00ED\u00F3\u00FA\u00F1\u00D1\u00AA\u00BA'
    '\u00BF\u2310\u00AC\u00BD\u00BC\u00A1\u00AB\u00BB'
    '\u2591\u2592\u2593\u2502\u2524\u2561\u2562\u2556'
    '\u2555\u2563\u2551\u2557\u255D\u255C\u255B\u2510'
    '\u2514\u2534\u252C\u251C\u2500\u253C\u255E\u255F'
    '\u255A\u2554\u2569\u2566\u2560\u2550\u256C\u2567'
    '\u2568\u2564\u2565\u2559\u2558\u2552\u2553\u256B'
    '\u256A\u2518\u250C\u2588\u2584\u258C\u2590\u2580'
    '\u03B1\u00DF\u0393\u03C0\u03A3\u03C3\u00B5\u03C4'
    '\u03A6\u0398\u03A9\u03B4\u221E\u03C6\u03B5\u2229'
    '\u2261\u00B1\u2265\u2264\u2320\u2321\u00F7\u2248'
    '\u00B0\u2219\u00B7\u221A\u207F\u00B2\u25A0\u00A0'
)

def cp437_decode(data):
    out = []
    for b in data:
        if 32 <= b < 127:
            out.append(chr(b))
        elif b >= 128:
            out.append(_EXT[b - 128])
        elif b == 0x0A:
            out.append('\n')
        elif b == 0x0D:
            out.append('\r')
        elif b == 0x09:
            out.append('\t')
        else:
            out.append('.')
    return ''.join(out)


class Rshell2Client:
    def __init__(self, host, port):
        self.host = host
        self.port = port
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setblocking(False)
        self.sock.bind(('', 0))
        self.seq = 0
        self.connected = False
        self.welcome = ''
        self.output = ''
        self.cmd_done = False
        self.exitcode = 0
        self._lock = threading.Lock()

    def _send(self, pkt_type, payload=b''):
        hdr = struct.pack(HDR_FMT, pkt_type, self.seq & 0xFF, len(payload))
        self.seq += 1
        self.sock.sendto(hdr + payload, (self.host, self.port))

    def hello(self, timeout=5.0):
        self._send(PKT_HELLO, b'rshell2-client\x00')
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                data, _ = self.sock.recvfrom(4096)
            except BlockingIOError:
                time.sleep(0.01)
                continue
            if len(data) < HDR_SIZE:
                continue
            ptype, _, length = struct.unpack(HDR_FMT, data[:HDR_SIZE])
            if ptype == PKT_WELCOME:
                payload = data[HDR_SIZE:HDR_SIZE + length]
                nul = payload.find(0)
                self.welcome = payload[:nul].decode('ascii', 'replace') if nul >= 0 else ''
                self.connected = True
                return True
        return False

    def send_key(self, ascii_val, scancode):
        payload = struct.pack('BB', ascii_val, scancode)
        self._send(PKT_KEY, payload)

    def send_cmd(self, cmd):
        with self._lock:
            self.output = ''
            self.cmd_done = False
            self.exitcode = 0
        self._send(PKT_CMD, cmd.encode('ascii', 'replace') + b'\x00')

    def send_ping(self):
        self._send(PKT_PING)

    def poll(self):
        try:
            data, _ = self.sock.recvfrom(4096)
        except BlockingIOError:
            return None, b''

        if len(data) < HDR_SIZE:
            return None, b''

        ptype, _, length = struct.unpack(HDR_FMT, data[:HDR_SIZE])
        payload = data[HDR_SIZE:HDR_SIZE + length]

        if ptype == PKT_CMD_OUT:
            text = cp437_decode(payload)
            with self._lock:
                self.output += text

        elif ptype == PKT_CMD_DONE:
            with self._lock:
                if len(payload) >= 2:
                    self.exitcode = struct.unpack('<H', payload[:2])[0]
                self.cmd_done = True

        return ptype, payload

    def wait_cmd(self, timeout=60.0, early_text=None):
        deadline = time.time() + timeout
        while time.time() < deadline:
            pkt, _ = self.poll()
            with self._lock:
                if self.cmd_done:
                    return self.output
                if early_text and early_text in self.output:
                    return self.output
            if pkt is None:
                time.sleep(0.005)
        return self.output

    def send_file_data(self, data):
        self._send(PKT_FILE_DATA, data)

    def send_file_end(self):
        self._send(PKT_FILE_END)

    def upload_file(self, local_path, remote_path):
        """Upload a local file to DOS. Returns (success, output)."""
        import os
        if not os.path.isfile(local_path):
            return False, f'Local file not found: {local_path}\n'

        file_size = os.path.getsize(local_path)

        self.send_cmd(f'!put {remote_path}')
        output = self.wait_cmd(timeout=10.0, early_text='READY')

        if 'READY' not in output:
            return False, output

        with self._lock:
            self.output = ''
            self.cmd_done = False

        chunk_size = 1400
        sent = 0
        with open(local_path, 'rb') as f:
            while True:
                chunk = f.read(chunk_size)
                if not chunk:
                    break
                self.send_file_data(chunk)
                sent += len(chunk)
                time.sleep(0.05)

        time.sleep(0.2)
        self.send_file_end()

        output = self.wait_cmd(timeout=10.0)
        return True, output

    def _recv_file(self, local_path, timeout=60.0):
        """Receive FILE_DATA/FILE_END/CMD_DONE sequence into a local file."""
        total = 0
        got_data = False
        got_file_end = False
        f = None
        deadline = time.time() + timeout
        while time.time() < deadline:
            pkt, payload = self.poll()
            if pkt == PKT_FILE_DATA:
                if f is None:
                    f = open(local_path, 'wb')
                f.write(payload)
                total += len(payload)
                got_data = True
            elif pkt == PKT_FILE_END:
                got_file_end = True
            elif pkt == PKT_CMD_DONE:
                if not got_file_end:
                    time.sleep(0.05)
                    while True:
                        pkt2, payload2 = self.poll()
                        if pkt2 == PKT_FILE_DATA:
                            if f is None:
                                f = open(local_path, 'wb')
                            f.write(payload2)
                            total += len(payload2)
                            got_data = True
                        elif pkt2 is None:
                            break
                if f is not None:
                    f.close()
                    f = None
                break
            elif pkt is None:
                time.sleep(0.005)

        with self._lock:
            msg = self.output

        return got_data, total, msg

    def download_file(self, remote_path, local_path):
        """Download a file from DOS to host. Returns (success, message)."""
        with self._lock:
            self.output = ''
            self.cmd_done = False
            self.exitcode = 0
        self._send(PKT_CMD, f'!get {remote_path}'.encode('ascii', 'replace') + b'\x00')

        got_data, total, msg = self._recv_file(local_path)

        if not got_data and msg:
            return False, msg
        return True, f'Downloaded {total} bytes to {local_path}\n{msg}'

    def capture_screen(self, local_path):
        """Capture DOS screen VRAM to a local file. Returns (success, message)."""
        with self._lock:
            self.output = ''
            self.cmd_done = False
            self.exitcode = 0
        self.send_cmd('!screen')

        got_data, total, msg = self._recv_file(local_path)

        if not got_data and msg:
            return False, msg
        return True, f'Captured {total} bytes to {local_path}\n{msg}'

    def close(self):
        self.sock.close()


def _print_output(text):
    for line in text.split('\n'):
        print(line.rstrip('\r'))


def _run_batch(client, args):
    """Handle --cmd, --put, or --get. Returns exit code."""
    if args.cmd is not None:
        client.send_cmd(args.cmd)
        output = client.wait_cmd(timeout=args.cmd_timeout)
        _print_output(output)
        return client.exitcode

    if args.put is not None:
        local_path, remote_path = args.put
        ok, output = client.upload_file(local_path, remote_path)
        _print_output(output)
        return 0 if ok else 1

    if args.get is not None:
        remote_path, local_path = args.get
        ok, msg = client.download_file(remote_path, local_path)
        _print_output(msg)
        return 0 if ok else 1

    if args.screen is not None:
        ok, msg = client.capture_screen(args.screen)
        _print_output(msg)
        return 0 if ok else 1

    if args.key is not None:
        keys = parse_key_spec(args.key)
        for ascii_val, scancode in keys:
            client.send_key(ascii_val, scancode)
            time.sleep(0.02)
        return 0

    return 0


def main():
    parser = argparse.ArgumentParser(description='RSHELL2 Client')
    parser.add_argument('--host', default='localhost')
    parser.add_argument('--port', type=int, default=8888)
    parser.add_argument('--timeout', type=float, default=5.0)
    parser.add_argument('--cmd', metavar='COMMAND',
                        help='Run a single command and exit')
    parser.add_argument('--put', nargs=2, metavar=('LOCAL', 'REMOTE'),
                        help='Upload a file and exit')
    parser.add_argument('--get', nargs=2, metavar=('REMOTE', 'LOCAL'),
                        help='Download a file and exit')
    parser.add_argument('--screen', metavar='LOCAL_PATH',
                        help='Capture screen VRAM (4000 bytes) and exit')
    parser.add_argument('--key', metavar='KEYSPEC',
                        help='Send key(s) and exit (e.g. "hello", "enter", "alt+f2")')
    parser.add_argument('--cmd-timeout', type=float, default=240.0,
                        help='Timeout for --cmd (default: 240s)')
    args = parser.parse_args()

    batch_mode = (args.cmd is not None or args.put is not None
                  or args.get is not None or args.screen is not None
                  or args.key is not None)

    client = Rshell2Client(args.host, args.port)

    if not batch_mode:
        print(f'Connecting to {args.host}:{args.port}...')

    if not client.hello(timeout=args.timeout):
        if not batch_mode:
            print('Failed to connect. Is RSHELL2 running in DOS?')
        else:
            print('ERROR: Failed to connect', file=sys.stderr)
        sys.exit(1)

    if batch_mode:
        rc = _run_batch(client, args)
        client.close()
        sys.exit(rc)

    print(f'Connected: {client.welcome}')
    print('Type commands. Use "exit" to disconnect, Ctrl-C to quit.\n')

    stop_ping = threading.Event()
    def ping_loop():
        while not stop_ping.is_set():
            client.send_ping()
            stop_ping.wait(5.0)
    pt = threading.Thread(target=ping_loop, daemon=True)
    pt.start()

    try:
        while True:
            try:
                cmd = input('DOS> ')
            except EOFError:
                break

            cmd = cmd.strip()
            if not cmd:
                continue

            if cmd.startswith('!screen'):
                parts = cmd.split(None, 1)
                local_path = parts[1] if len(parts) >= 2 else '/tmp/vram.bin'
                ok, msg = client.capture_screen(local_path)
                _print_output(msg)
                continue

            if cmd.startswith('!get '):
                parts = cmd.split(None, 2)
                if len(parts) < 2:
                    print('Usage: !get <remote_path> [local_path]')
                    continue
                remote_path = parts[1]
                if len(parts) >= 3:
                    local_path = parts[2]
                else:
                    import os
                    local_path = os.path.basename(remote_path)
                ok, msg = client.download_file(remote_path, local_path)
                _print_output(msg)
                continue

            if cmd.startswith('!put '):
                parts = cmd.split(None, 2)
                if len(parts) < 2:
                    print('Usage: !put <local_path> [remote_path]')
                    continue
                local_path = parts[1]
                if len(parts) >= 3:
                    remote_path = parts[2]
                else:
                    import os
                    remote_path = os.path.basename(local_path).upper()
                ok, output = client.upload_file(local_path, remote_path)
                _print_output(output)
                continue

            if cmd.startswith('!key '):
                arg = cmd[5:]
                keys = parse_key_spec(arg)
                for ascii_val, scancode in keys:
                    client.send_key(ascii_val, scancode)
                    time.sleep(0.02)
                print(f'Sent {len(keys)} key(s)')
                continue

            client.send_cmd(cmd)
            output = client.wait_cmd()
            _print_output(output)

            if cmd.lower() in ('exit', 'quit'):
                break

    except KeyboardInterrupt:
        print('\nDisconnected.')
    finally:
        stop_ping.set()
        client.close()


if __name__ == '__main__':
    main()
