#!/usr/bin/env python3
"""Send files to a dmod-boot device over its UART console (YMODEM batch).

The device's dmell receives them with its `ymodem` command: this script
types `ymodem recv -d DEST` into the console, waits for the receiver's
'C' and sends every file - its name (with directories) under DEST:

    ymodem_send.py build/sdcard                         (the card's root)
    ymodem_send.py --dest views view.dmv fonts/         (views/ on the card)
    ymodem_send.py --dest /mnt/sd local/dir=remote/dir  (that directory)

A DEST that is not absolute is on the SD card: the card is found on the
device - `ls /mnt`, where automount mounts every card (/mnt/<label>, or
/mnt/<node name>) - when it has one; --card NAME picks one of several,
--card none sends under the shell's current directory instead.

Shell commands can be run first (--run, "-" before one lets it fail) - e.g. to create and mount
a file system the files then go to - and --ensure-dir DIR fails unless DIR is there on the device:

    ymodem_send.py --run "-umount /ext" --run "mklittlefs /dev/dmspiflashx/flash" --run "mount ... /ext"

--port auto looks for the serial port of the board: every /dev/ttyACM* and /dev/ttyUSB* is asked for the DMBOOT_BOARD and
DMBOOT_BUILD_ID the firmware sets in its environment (`echo`), and the one whose board is --board (and, when there are
several, whose build is --build-id) is used. --require-build waits for exactly that build (after a flash). Ports of a USB
vendor can be left out (--skip-vendor) or the only ones asked (--only-vendor): opening the port of an ESP32-S3 (303a) resets it.

A FILE is sent by its name, a DIR with everything in it (names relative
to it), SRC=NAME as NAME (a directory: under NAME). Only the standard
library (termios): no pyserial needed.
"""

import argparse
import fcntl
import glob
import os
import re
import select
import socket
import sys
import termios
import time
import tty
import zlib

SOH, STX, EOT, ACK, NAK, CAN, CRC = 0x01, 0x02, 0x04, 0x06, 0x15, 0x18, ord('C')
BAUDS = {
    9600: termios.B9600, 19200: termios.B19200, 38400: termios.B38400, 57600: termios.B57600,
    115200: termios.B115200, 230400: termios.B230400, 460800: getattr(termios, 'B460800', None),
    921600: getattr(termios, 'B921600', None),
}


class Failure(Exception):
    pass


def other_users(port):
    """(pid, program) of the other processes that have `port` open - a terminal program on it would take the
    answers and type into the shell with the script"""
    users = []
    try:
        target = os.path.realpath(port)
        for pid in os.listdir('/proc'):
            if not pid.isdigit() or int(pid) == os.getpid():
                continue
            try:
                for fd in os.listdir(f'/proc/{pid}/fd'):
                    if os.path.realpath(f'/proc/{pid}/fd/{fd}') == target:
                        with open(f'/proc/{pid}/comm') as f:
                            users.append((int(pid), f.read().strip()))
                        break
            except OSError:
                continue
    except OSError:
        pass
    return users


class Link:
    """Bytes in and out: a serial port, a TCP socket (--port tcp:HOST:PORT, the UART of Renode), or stdin / stdout (--stdio, tests)"""

    retries = 0
    sock = None

    def __init__(self, port, baud):
        if port is not None and port.startswith('tcp:'):
            host, _, number = port[4:].rpartition(':')
            try:
                self.sock = socket.create_connection((host or '127.0.0.1', int(number)), timeout=10)
            except (OSError, ValueError) as e:
                raise Failure(f'{port}: {e}')
            self.sock.settimeout(None)
            self.rfd = self.wfd = self.sock.fileno()
            self.saved = None
            return
        if port is None:
            self.rfd, self.wfd, self.saved = sys.stdin.fileno(), sys.stdout.fileno(), None
            return
        users = other_users(port)
        if users:
            raise Failure(f'{port} is open in {", ".join(f"{name} (pid {pid})" for pid, name in users)}: close it '
                          '(two programs on one console take each other\'s answers)')
        fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
        try:
            fcntl.ioctl(fd, termios.TIOCEXCL)          # (no other program can open it meanwhile)
        except OSError:
            pass
        self.saved = termios.tcgetattr(fd)
        tty.setraw(fd)
        attrs = termios.tcgetattr(fd)
        speed = BAUDS.get(baud)
        if speed is None:
            raise Failure(f'unsupported baud rate {baud}')
        attrs[4] = attrs[5] = speed
        attrs[2] = (attrs[2] & ~termios.CRTSCTS) | termios.CLOCAL | termios.CREAD
        termios.tcsetattr(fd, termios.TCSANOW, attrs)
        termios.tcflush(fd, termios.TCIOFLUSH)
        self.rfd = self.wfd = fd

    def close(self):
        if self.sock is not None:
            self.sock.close()
        if self.saved is not None:
            termios.tcsetattr(self.rfd, termios.TCSADRAIN, self.saved)
            os.close(self.rfd)

    def write(self, data):
        view = memoryview(data)
        while view:
            n = os.write(self.wfd, view)
            view = view[n:]

    def read(self, timeout):
        """One byte, None after `timeout` seconds"""
        ready, _, _ = select.select([self.rfd], [], [], timeout)
        if not ready:
            return None
        b = os.read(self.rfd, 1)
        if not b:
            raise Failure('the device closed the connection')
        return b[0]

    def drain(self, quiet=0.2, limit=3.0):
        """What the device says until it is quiet (at most `limit` seconds: a log that never stops)"""
        out = bytearray()
        until = time.monotonic() + limit
        try:
            while time.monotonic() < until and (b := self.read(quiet)) is not None:
                out.append(b)
        except Failure:
            pass                        # (closed: what it said is all)
        return bytes(out)


def crc16(data):
    crc = 0
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else (crc << 1)
            crc &= 0xFFFF
    return crc


def packet(number, data, size):
    data = data.ljust(size, b'\x1a' if number else b'\x00')
    c = crc16(data)
    return bytes([SOH if size == 128 else STX, number & 0xFF, 0xFF - (number & 0xFF)]) + data + bytes([c >> 8, c & 0xFF])


HEADER_TIMEOUT = 60.0


class Unwritable(Exception):
    """The device cancelled the transfer at its first file (what it said is the message)"""


def wait_for(link, wanted, timeout, what):
    """One of `wanted` (bytes) - others skipped; CAN CAN: the device gave up"""
    end = time.monotonic() + timeout
    cans = 0
    skipped = bytearray()
    while time.monotonic() < end:
        b = link.read(max(0.0, end - time.monotonic()))
        if b is None:
            break
        if b == CAN:
            cans += 1
            if cans >= 2:
                said = clean(link.drain(0.5, 2.0)).strip()
                hint = ' (-5: a write failed - the file system is most likely full)' if 'failed (-5)' in said else ''
                raise Failure(f'the device cancelled ({what})' + (f', it said: {said!r}' if said else '') + hint)
            continue
        cans = 0
        if b in wanted:
            return b
        skipped.append(b)
    said = (bytes(skipped) + link.drain(0.5, 2.0)).decode(errors='replace').strip()
    raise Failure(f'no answer from the device ({what})' + (f', it said: {said!r}' if said else ''))


def send_packet(link, number, data, size, what, retries=10, timeout=3.0):
    p = packet(number, data, size)
    naks = silent = 0
    for attempt in range(retries):
        if attempt > 0:
            link.retries += 1
        link.write(p)
        try:
            if wait_for(link, (ACK, NAK), timeout, what) == ACK:
                return
            naks += 1
        except Failure as e:
            if 'cancelled' in str(e):
                raise
            silent += 1
    said = clean(link.drain(0.5, 3.0)).strip()
    raise Failure(f'{what}: not acknowledged ({naks} x NAK, {silent} x silence of {timeout:.0f} s)'
                  + (f', the device said: {said[-600:]!r}' if said else ', the device said nothing'))


def send_file(link, path, name, block, progress):
    size = os.path.getsize(path)
    header = name.encode() + b'\x00' + str(size).encode() + b'\x00'
    if len(header) > 128:
        raise Failure(f'{name}: name too long for YMODEM')
    # (the device creates the file before it answers - a littlefs directory may compact first, seconds on a slow
    # flash; a header sent again meanwhile is a second packet to the receiver and the two lose each other)
    send_packet(link, 0, header, 128, f'{name}: header', timeout=HEADER_TIMEOUT)
    wait_for(link, (CRC,), 10.0, f'{name}: data')
    sent, number = 0, 1
    with open(path, 'rb') as f:
        while chunk := f.read(block):
            send_packet(link, number, chunk, 128 if len(chunk) <= 128 else block, f'{name}: block {number}')
            number += 1
            sent += len(chunk)
            progress(name, sent, size)
    for attempt in range(10):
        link.write(bytes([EOT]))
        if wait_for(link, (ACK, NAK), 10.0, f'{name}: end') == ACK:
            break
    # (the device puts the file in place - removes the old one, renames the temporary - before it asks for the next:
    # on a slow flash or a loaded simulator that is more than 10 s)
    wait_for(link, (CRC,), HEADER_TIMEOUT, f'{name}: next')
    return size


def receiver_ready(link, command, timeout):
    """The command's echo, then the receiver's 'C' - twice in a row (it sends one a second): not a 'C' of a log"""
    end = time.monotonic() + timeout
    seen, last = bytearray(), None
    while time.monotonic() < end:
        b = link.read(max(0.0, end - time.monotonic()))
        if b is None:
            return False
        if command not in seen:
            seen.append(b)
            if len(seen) > 4096:
                del seen[:2048]
            continue
        if b == CRC and last == CRC:
            return True
        last = b
    return False


PROMPT = re.compile(r'@\S*>')
LOG_LINE = re.compile(r'\[(ERROR|WARN|INFO|DEBUG|VERBOSE)\]')     # (a line of the log: 'module: [WARN] ...')


def clean(data):
    return re.sub(r'\x1b\[[0-9;]*[A-Za-z]', '', data.decode(errors='replace')).replace('\r', '')


def run_command(link, command, timeout):
    """Type a shell command, return what the console said until the shell was back at its prompt.

    The console is shared with the log: other threads' lines run into the echo and into the output, so the
    command's echo is not looked for - the shell prints one prompt when it is done (the prompts the Enter
    before it printed are drained first)."""
    link.write(b'\r')
    link.drain(0.5)
    link.write(command.encode() + b'\r')
    end = time.monotonic() + timeout
    seen = bytearray()
    while time.monotonic() < end:
        b = link.read(0.6)
        if b is not None:
            seen.append(b)
        if PROMPT.search(clean(seen)):
            seen += link.drain(0.3)     # (the prompt is back: the rest of the output; a log that never stops is no reason to wait)
            return clean(seen)
    # (what the device said is all there is to go by when it hangs: the last lines of it)
    tail = '\n'.join(clean(seen).splitlines()[-30:])
    raise Failure(f'"{command}" did not finish in {timeout:.0f} s' + (f'; the console said:\n{tail}' if tail else '; the console said nothing'))


def abort_receiver(link):
    """Leave a ymodem receiver the device still runs (one of an earlier failed run answers 'C' / NAK for ever and takes
    what is typed for data): CAN CAN, then wait for the shell"""
    link.write(bytes([CAN] * 4))
    link.drain(1.0, 3.0)
    wait_shell(link, 5.0, cancel_stale=False)


def wait_shell(link, wait, cancel_stale=True):
    """The shell answers: a prompt comes back to Enter - looked for again for `wait` seconds (the device is starting).
    A ymodem receiver of an earlier run (it says only 'C' or NAK) is cancelled: it would take every Enter for data."""
    until = time.monotonic() + wait
    while True:
        link.write(b'\r')
        said = link.drain(0.8)
        if PROMPT.search(clean(said)):
            return
        if cancel_stale and (NAK in said or CRC in said) and not said.strip(bytes([NAK, CRC, 13, 10])):
            link.write(bytes([CAN] * 4))
            link.drain(1.0, 3.0)
            continue
        if time.monotonic() >= until:
            raise Failure('the shell does not answer (is the console on this port?)')


def failed(command, said):
    """The command's own error message: 'mount: [ERROR] ...' / 'DEVICE: cannot ...' (log lines of others are not it)"""
    name = command.split()[0]
    return re.search(rf'{re.escape(name)}: \[ERROR\]|: cannot ', said) is not None


def run_commands(link, commands, timeout, log):
    for command in commands:
        tolerant = command.startswith('-')
        command = command.lstrip('-').strip()
        log(f'  $ {command}')
        said = run_command(link, command, timeout)
        errors = [line.strip() for line in said.splitlines() if failed(command, line)]
        for line in errors:
            log(f'    {line}')
        if errors and not tolerant:
            raise Failure(f'"{command}" failed')


def ensure_dir(link, path, timeout):
    said = run_command(link, f'ls {path}', timeout)
    if re.search(r"Cannot access '" + re.escape(path), said) or 'No such file' in said:
        raise Failure(f'{path} is not there on the device (not mounted?)')


def mounted_cards(link):
    """What /mnt holds on the device - the cards automount mounted"""
    link.write(b'\r')
    link.drain()
    link.write(b'ls /mnt\r')
    said = link.drain(0.5).decode(errors='replace')
    said = re.sub(r'\x1b\[[0-9;]*[A-Za-z]', '', said)
    if 'ls /mnt' not in said or 'ERROR' in said:
        return []                       # (the shell not answering yet - starting -, or no /mnt)
    said = said.split('ls /mnt', 1)[1]                      # (what the echo is followed by - it may run into it)
    said = re.sub(r'\S*@\S*>', '', said)                   # (the prompts)
    names = []
    for line in said.replace('\r', '\n').split('\n'):
        names += [n for n in re.split(r'\s{2,}', line.strip()) if n and not LOG_LINE.search(n)]   # (another thread's log line run into it)
    return [n for n in names if re.fullmatch(r'[\x21-\x7e][\x20-\x7e]*', n)]   # (not what the line had before)


def find_card(link, card, wait, log):
    """The card's directory: CARD, or the one card mounted - looked for again for `wait` seconds"""
    until = time.monotonic() + wait
    while True:
        cards = mounted_cards(link)
        if card != 'auto' and card in cards:
            return f'/mnt/{card}'
        if card == 'auto' and len(cards) == 1:
            return f'/mnt/{cards[0]}'
        if card == 'auto' and len(cards) > 1:
            raise Failure(f'more than one card on the device ({", ".join(cards)}): pick one with --card, '
                          'or give an absolute --dest')
        if time.monotonic() >= until:
            what = f'no card {card} in /mnt' if card != 'auto' else 'no card mounted in /mnt'
            raise Failure(f'{what} (found: {", ".join(cards) or "nothing"}) - is the card in, formatted (FAT)?')
        log('  waiting for the card ...')
        time.sleep(2.0)


def destination(link, args, log):
    """Where the files go: --dest as it is (absolute), or under the card"""
    if args.dest.startswith('/') or args.card == 'none':
        return args.dest
    root = find_card(link, args.card, args.wait, log)
    dest = f'{root}/{args.dest.strip("/")}' if args.dest.strip('/') else root
    log(f'  to {dest}')
    return dest


SUM_LINE = re.compile(r'^#SUM ([0-9a-fA-F]+) (\d+) (.+?)\s*$')
FS_LINE = re.compile(r'^#SUM-FS (\d+) (\d+) (\d+)\s*$')


def device_sums(link, dest, timeout=30.0):
    """({name: (crc32, size)}, (free blocks, blocks, block size) or None) of the files under `dest` on the device
    (`ymodem sums`); (None, None) when it cannot tell (an older ymodem)"""
    link.write(b'\r')
    link.drain(0.5)
    link.write(f'ymodem sums -d {dest}\r'.encode())
    end = time.monotonic() + timeout
    seen = bytearray()
    while time.monotonic() < end:
        b = link.read(max(0.0, min(1.0, end - time.monotonic())))
        if b is None:
            continue
        seen.append(b)
        if seen.endswith(b'#SUM-END\n') or seen.endswith(b'#SUM-END\r\n'):
            break
        if seen.endswith(b'\n') and b'Usage: ymodem' in seen:
            return None, None           # (an older ymodem: no such command)
    else:
        return None, None
    sums, fs = {}, None
    for line in clean(bytes(seen)).split('\n'):
        m = SUM_LINE.match(line.strip())
        if m:
            sums[m.group(3)] = (int(m.group(1), 16), int(m.group(2)))
        m = FS_LINE.match(line.strip())
        if m:
            fs = tuple(int(g) for g in m.groups())
    return sums, fs


def check_room(todo, sums, fs):
    """Fail at once when the volume cannot take what is to be sent, even counting the room the files they replace give
    back (whole blocks; the directories and the file system's own data come on top, so what passes may still not fit -
    but what is refused never would). The device cannot tell: nothing is refused."""
    if fs is None:
        return
    free, _, block = fs
    blocks = lambda size: -(-size // block)
    need = sum(blocks(os.path.getsize(p)) for p, _ in todo)
    back = sum(blocks(sums[n][1]) for _, n in todo if n in sums)
    if need - back > free:
        raise Failure(f'the files do not fit: {need} blocks of {block} bytes are to be written, the {back} the same '
                      f'files have now are given back, and only {free} are free - send less (fewer modules, '
                      'no licenses, fewer small files: each takes a whole block)')


def local_sum(path):
    crc = 0
    with open(path, 'rb') as f:
        while chunk := f.read(65536):
            crc = zlib.crc32(chunk, crc)
    return crc & 0xFFFFFFFF, os.path.getsize(path)


def changed(files, sums):
    """The files the device does not have as they are (the same size and CRC-32), the biggest first: they need the most room
    and the most time, and what is left to send fits in what is freed"""
    todo = [(p, n) for p, n in files if sums is None or sums.get(n) != local_sum(p)]
    return sorted(todo, key=lambda f: os.path.getsize(f[0]), reverse=True)


def files_of(sources):
    """(local path, name sent) of every source"""
    out = []
    for source in sources:
        local, _, name = source.partition('=')
        if os.path.isdir(local):
            for root, dirs, names in os.walk(local):
                dirs[:] = sorted(d for d in dirs if not d.startswith('.'))
                for n in sorted(names):
                    if n.startswith('.'):
                        continue                # (.download_complete, ...)
                    full = os.path.join(root, n)
                    rel = os.path.relpath(full, local).replace(os.sep, '/')
                    out.append((full, f'{name.rstrip("/")}/{rel}' if name else rel))
        elif os.path.isfile(local):
            out.append((local, name or os.path.basename(local)))
        else:
            raise Failure(f'{local}: no such file or directory')
    return out


PROBE = re.compile(r'DMBOOT:([\w.+-]*):([0-9A-Za-z]*)')


def usb_vendor(port):
    """The USB vendor id (hex, lower case) of a tty, '' when unknown"""
    try:
        path = os.path.realpath(f'/sys/class/tty/{os.path.basename(port)}/device')
        while path not in ('/', '/sys'):
            vendor = os.path.join(path, 'idVendor')
            if os.path.exists(vendor):
                with open(vendor) as f:
                    return f.read().strip().lower()
            path = os.path.dirname(path)
    except OSError:
        pass
    return ''


def candidate_ports(args):
    ports = sorted(glob.glob('/dev/ttyACM*')) + sorted(glob.glob('/dev/ttyUSB*'))
    out = []
    for port in ports:
        vendor = usb_vendor(port)
        if args.only_vendor and vendor != args.only_vendor.lower():
            continue
        if args.skip_vendor and vendor == args.skip_vendor.lower():
            continue
        out.append(port)
    return out


def identify(port, baud):
    """(board, build id) the firmware on `port` tells about itself, None when no dmell answers there"""
    try:
        link = Link(port, baud)
    except (Failure, OSError):
        return None                     # (open in another program, no access, gone)
    try:
        wait_shell(link, 2.5)
        said = run_command(link, 'echo DMBOOT:$DMBOOT_BOARD:$DMBOOT_BUILD_ID', 5.0)
        m = PROBE.search(said)
        return (m.group(1), m.group(2)) if m else ('', '')       # (a shell, but a firmware without the variables)
    except (Failure, OSError):
        return None
    finally:
        link.close()


def find_port(args, log):
    """The port of the board args.board (the build args.build_id), looked for again for args.wait seconds"""
    if not args.board:
        raise Failure('--port auto needs --board (the name of the board the firmware tells about itself)')
    until = time.monotonic() + max(args.wait, 3.0)
    while True:
        found = {}
        for port in candidate_ports(args):
            who = identify(port, args.baud)
            if who is not None:
                found[port] = who
        boards = [p for p, (b, _) in found.items() if b == args.board]
        exact = [p for p in boards if args.build_id and found[p][1] == args.build_id]
        if exact:
            log(f'  {args.board} (build {args.build_id}) is on {exact[0]}')
            return exact[0]
        if boards and not args.require_build:
            if len(boards) == 1:
                port = boards[0]
                if args.build_id and found[port][1] != args.build_id:
                    log(f'  {args.board} is on {port}, but it runs build {found[port][1] or "?"}, not {args.build_id}')
                else:
                    log(f'  {args.board} is on {port}')
                return port
            if time.monotonic() >= until:
                raise Failure(f'more than one {args.board} is connected ({", ".join(f"{p}: build {found[p][1]}" for p in boards)}) '
                              'and none runs this build: pick the port with --port')
        if time.monotonic() >= until:
            seen = ', '.join(f'{p}: {b or "?"}/{i or "?"}' for p, (b, i) in found.items()) or 'no console answered'
            what = f'{args.board}, build {args.build_id}' if args.require_build else args.board
            raise Failure(f'no port of {what} found ({seen}); give the port with --port /dev/ttyACMx (DMBOOT_UPLOAD_PORT)')
        log('  looking for the board ...')
        time.sleep(1.0)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('sources', nargs='*', help='FILE, DIR or SRC=NAME')
    ap.add_argument('--run', action='append', default=[], metavar='COMMAND',
                    help='a shell command to run first (repeatable); a leading "-" lets it fail')
    ap.add_argument('--ensure-dir', metavar='DIR', help='fail unless DIR exists on the device (it is listed)')
    ap.add_argument('--format-run', action='append', default=[], metavar='COMMAND',
                    help='when the device cannot create the first file (no directory, nothing mounted there): run these shell '
                         'commands (repeatable; a leading "-" lets one fail) - they create the file system - and send again once')
    ap.add_argument('--timeout', type=float, default=60.0, metavar='SECONDS', help='a --run command may take this long')
    ap.add_argument('--port', default='/dev/ttyACM0', help='the device console (default /dev/ttyACM0; auto: the port of --board)')
    ap.add_argument('--baud', type=int, default=921600)
    ap.add_argument('--board', default='', help='--port auto: the DMBOOT_BOARD of the board looked for')
    ap.add_argument('--build-id', default='', help='--port auto: its DMBOOT_BUILD_ID (preferred when several boards match)')
    ap.add_argument('--require-build', action='store_true', help='--port auto: only the --build-id one (wait for it)')
    ap.add_argument('--only-vendor', default='', metavar='HEX', help='--port auto: ask only ports of this USB vendor id')
    ap.add_argument('--skip-vendor', default='', metavar='HEX', help='--port auto: leave out ports of this USB vendor id (303a: ESP32-S3, reset by opening)')
    ap.add_argument('--print-port', action='store_true', help='print the port --port auto finds and exit')
    ap.add_argument('--dest', default='', help='the directory on the device the names are under: absolute, '
                    'or on the SD card (default: the card\'s root)')
    ap.add_argument('--card', default='auto', metavar='NAME',
                    help='the card a relative --dest is on: its name in /mnt (auto: the one there is; none: '
                    'under the shell\'s current directory)')
    ap.add_argument("--block", type=int, choices=(128, 1024), default=1024,
                    help='YMODEM block size (default 1024)')
    ap.add_argument('--no-sums', action='store_true', help='send every file: do not ask the device which ones it has already')
    ap.add_argument('--no-command', action='store_true', help='ymodem recv is already running')
    ap.add_argument('--wait', type=float, default=0.0, metavar='SECONDS',
                    help='the device may still be starting: type the command again until it answers (after a flash)')
    ap.add_argument('--stdio', action='store_true', help='stdin / stdout instead of a port (tests)')
    ap.add_argument('--quiet', action='store_true')
    args = ap.parse_args()

    files = files_of(args.sources)
    log = (lambda *a: None) if args.quiet else (lambda *a: print(*a, file=sys.stderr, flush=True))

    def progress(name, sent, size):
        if not args.quiet:
            print(f'\r  {name}: {sent * 100 // max(size, 1)}%', end='', file=sys.stderr, flush=True)

    try:
        if args.port == 'auto' and not args.stdio:
            args.port = find_port(args, log)
        if args.print_port:
            print(args.port)
            return 0
        link = Link(None if args.stdio else args.port, args.baud)
    except Failure as e:
        print(f'ymodem_send: {e}', file=sys.stderr)
        return 1
    transferring = False
    commanded = False

    def make_filesystem(reason):
        log(f'  {reason}')
        log(f'  creating the file system ({len(args.format_run)} command(s)) - ALL DATA ON IT IS LOST')
        wait_shell(link, 5.0)
        run_commands(link, args.format_run, args.timeout, log)
        if args.ensure_dir:
            ensure_dir(link, args.ensure_dir, args.timeout)

    try:
        if args.run or args.ensure_dir:
            wait_shell(link, args.wait)
            run_commands(link, args.run, args.timeout, log)
            if args.ensure_dir:
                try:
                    ensure_dir(link, args.ensure_dir, args.timeout)
                except Failure as e:
                    if not args.format_run:
                        raise
                    make_filesystem(str(e))
        if not files:
            return 0

        def transfer():
            nonlocal transferring, commanded
            todo = changed(files, None)         # (all of them, the biggest first)
            if args.no_command:
                wait_for(link, (CRC,), 15.0, 'the receiver')
            else:
                dest = destination(link, args, log)
                if not args.no_sums:
                    wait_shell(link, args.wait)
                    sums, fs = device_sums(link, dest or '.')
                    if sums is None:
                        log('  the device cannot tell which files it has (older ymodem): sending all')
                    else:
                        todo = changed(files, sums)
                        log(f'  {len(files) - len(todo)} of {len(files)} file(s) are on the device already'
                            + (f', sending {len(todo)} ({sum(os.path.getsize(p) for p, _ in todo)} bytes)' if todo else ''))
                        if not todo:
                            return
                        check_room(todo, sums, fs)
                command = f'ymodem recv -d {dest}' if dest else 'ymodem recv'
                until = time.monotonic() + args.wait
                while True:
                    link.write(b'\r')
                    said = link.drain()
                    if not PROMPT.search(clean(said)) and (bytes([NAK]) in said or CRC in said):
                        log('  a ymodem receiver of an earlier run is still waiting - cancelling it')
                        abort_receiver(link)
                    link.write(command.encode() + b'\r')
                    commanded = True
                    if receiver_ready(link, command.encode(), 8.0):
                        break
                    # (not there yet: if it starts after all, it would eat the next command - leave it)
                    abort_receiver(link)
                    commanded = False
                    if time.monotonic() >= until:
                        raise Failure('no ymodem receiver answered (is the console on this port, ymodem installed?)')
                    log('  waiting for the device ...')
            transferring = True
            start, total = time.monotonic(), 0
            for index, (path, name) in enumerate(todo):
                try:
                    total += send_file(link, path, name, args.block, progress)
                except Failure as e:
                    if index == 0 and 'cancelled' in str(e):
                        raise Unwritable(link.drain(0.5).decode(errors='replace'))
                    raise
                log(f'\r  {name}: {os.path.getsize(path)} bytes')
            send_packet(link, 0, b'', 128, 'the end of the batch')
            seconds = max(time.monotonic() - start, 0.001)
            said = link.drain(0.5).decode(errors='replace').strip()
            log(f'{len(todo)} file(s), {total} bytes in {seconds:.1f} s ({total / seconds / 1024:.1f} KiB/s)'
                + (f', {link.retries} block(s) sent again' if link.retries else ''))
            if said:
                log(f'device: {said.splitlines()[0] if said.startswith("ymodem") else said}')
            if re.search(r'ymodem: (cannot write|failed)', said):
                raise Failure(said.splitlines()[0])

        try:
            transfer()
        except Unwritable as e:
            # The first file could not be created: the directory is not there, nothing is mounted at it (a new chip
            # without a file system) or it is read-only. With --format-run the file system is made and the batch
            # sent again, once.
            said = re.sub(r'\x1b\[[0-9;]*[A-Za-z]', '', str(e))
            reason = next((l.strip() for l in said.splitlines() if 'ymodem: cannot write' in l),
                          'the first file cannot be written')
            if not args.format_run:
                raise Failure(reason)
            transferring = False
            make_filesystem(reason)
            try:
                transfer()
            except Unwritable:
                raise Failure('the first file cannot be written even after the file system was created')
        return 0
    except Failure as e:
        try:
            if transferring:
                link.write(bytes([CAN] * 4))     # (not into the shell: it would take them for commands)
            elif commanded:
                abort_receiver(link)
        except (OSError, Failure):
            pass
        print(f'ymodem_send: {e}', file=sys.stderr)
        return 1
    finally:
        link.close()


if __name__ == '__main__':
    sys.exit(main())
