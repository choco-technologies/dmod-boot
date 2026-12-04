#!/usr/bin/env python3
"""Regression test of the Elecrow DIS08070H firmware in the Espressif QEMU (esp32s3 machine).

  test_qemu_esp32s3.py <qemu-install-dir> <images-dir> <ext-dir>      (images: make-images.py; ext-dir: build/ext)

Boots the selector + bank A, works in the shell on the console (the UART0 of QEMU on a TCP socket): formats /ext and sends build/ext to it
with ymodem, as upload-ext does (the SD card, the touch, the tools and the network are modules of /ext, not of the firmware), restarts the
machine (the images are kept), formats the microSD card (an SD card on GP-SPI2 in the SPI mode, as on the board), writes a file to each,
restarts it once more and reads the files back.
"""
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import os

PROMPT = re.compile(rb"esp32s3fn16r8@/> $")
ANSI = re.compile(rb"\x1b\[[0-9;]*m")
PORT = 5555
BOOT_TIMEOUT = 300


class Machine:
    def __init__(self, qemu, flash, efuse, sd):
        self.cmd = [
            os.path.join(qemu, "bin", "qemu-system-xtensa"), "-L", os.path.join(qemu, "share", "qemu"),
            "-M", "esp32s3", "-display", "none", "-m", "8M",
            "-drive", f"file={flash},if=mtd,format=raw",
            "-drive", f"file={efuse},if=none,format=raw,id=efuse",
            "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse",
            "-global", "driver=ssi_psram,property=is_octal,value=true",
            "-drive", f"file={sd},if=sd,index=1,format=raw",
            "-serial", f"tcp::{PORT},server=on,wait=off", "-monitor", "none",
        ]

    def __enter__(self):
        self.proc = subprocess.Popen(self.cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        for _ in range(100):
            try:
                self.sock = socket.create_connection(("127.0.0.1", PORT))
                break
            except OSError:
                time.sleep(0.1)
        else:
            err = b""
            if self.proc.poll() is not None:
                err = self.proc.stderr.read()
            self.proc.kill()
            raise RuntimeError("cannot connect to the serial of QEMU (exit code %s): %s" %
                               (self.proc.poll(), err.decode("latin1")[-2000:]))
        self.sock.settimeout(0.2)
        self.log = b""
        try:
            self.wait_prompt(BOOT_TIMEOUT)
        except BaseException:
            self.__exit__()
            raise
        return self

    def __exit__(self, *a):
        save_log(self)
        self.sock.close()
        self.proc.kill()
        self.proc.wait()

    def wait_prompt(self, timeout):
        end = time.time() + timeout
        out = b""
        quiet = time.time()
        while time.time() < end:
            try:
                d = self.sock.recv(4096)
            except socket.timeout:
                d = b""
            out += d
            if d:
                quiet = time.time()
            elif time.time() - quiet > 3:
                # The log of a service that ends can come after the prompt (the prompt is no longer the last): ask for another
                self.sock.send(b"\r")
                quiet = time.time()
            if PROMPT.search(ANSI.sub(b"", out)):
                self.log += out
                return ANSI.sub(b"", out).decode("latin1")
        self.log += out
        raise TimeoutError("no prompt; the console says:\n" + ANSI.sub(b"", out).decode("latin1")[-2000:])

    def run(self, cmd, timeout=30):
        for ch in cmd + "\r":
            self.sock.send(ch.encode())
            time.sleep(0.005)
        return self.wait_prompt(timeout)


def check(cond, what, out=""):
    print(("PASS " if cond else "FAIL ") + what)
    if not cond:
        print(out)
        global failed
        failed = True


failed = False


def wait_for(m, cmd, text, timeout=60):
    """Runs the command until its output has the text (what the board needs a scan of the devices for)"""
    end = time.time() + timeout
    out = ""
    while time.time() < end:
        out = m.run(cmd)
        if text in out:
            return out
        time.sleep(1)
    return out


boots = 0


def save_log(m):
    """The whole console of a boot to $QEMU_LOG_DIR/boot<n>.log (the CI keeps the directory as an artifact)"""
    global boots
    boots += 1
    d = os.environ.get("QEMU_LOG_DIR")
    if d:
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, f"boot{boots}.log"), "wb") as f:
            f.write(ANSI.sub(b"", m.log).replace(b"\r", b""))
    # and to the output of the job, in a group (the artifact cannot always be downloaded), without the polling
    text = ANSI.sub(b"", m.log).decode("latin1").replace("\r", "")
    print(f"::group::console of boot {boots}")
    print("\n".join(l for l in text.split("\n") if not POLL.match(l.strip())))
    print("::endgroup::", flush=True)


# What the test types again and again (ls of /dev while it waits for a node) and what it says: not of interest in the log
POLL = re.compile(r"^(esp32s3fn16r8@/>.*|null  devkey.*|dmsdio0|0  .*)$")


def dump_log(m, what):
    """What the boot said about the drivers (the lines with a problem and the ones of the SD card): for a test that fails on the CI"""
    text = ANSI.sub(b"", m.log).decode("latin1").replace("\r", "")
    lines = [l for l in text.split("\n") if not POLL.match(l.strip())
             and re.search(r"ERROR|WARN|FAIL|dmspi|dmsdio|dmdma|dmgpio|dmfatfs|dmdevfs|dmell|load", l, re.I)]
    print(f"--- boot log ({what}): {len(lines)} lines of interest ---")
    print("\n".join(lines[-150:]))


def upload_ext(m, ext):
    """Sends the directory to /ext with scripts/ymodem_send.py (the console of QEMU is a TCP port: the test lets go of it for that)"""
    send = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ymodem_send.py")
    m.sock.close()
    r = subprocess.run([sys.executable, send, "--port", f"tcp:127.0.0.1:{PORT}", "--dest", "/ext", "--card", "none", "--block", "1024",
                        "--wait", "30", ext], capture_output=True, text=True, timeout=1500)
    m.sock = socket.create_connection(("127.0.0.1", PORT))
    m.sock.settimeout(0.2)
    return r.returncode == 0, (r.stdout + r.stderr)[-1500:]


def main():
    qemu, images, ext = sys.argv[1], sys.argv[2], sys.argv[3]
    work = tempfile.mkdtemp()
    flash = os.path.join(work, "flash.bin")
    shutil.copy(os.path.join(images, "flash.bin"), flash)      # QEMU writes into it
    sd = os.path.join(work, "sd.img")
    with open(sd, "wb") as f:
        f.truncate(64 * 1024 * 1024)                           # a blank card (a power of two: QEMU wants it)
    efuse = os.path.join(images, "efuse.bin")
    try:
        with Machine(qemu, flash, efuse, sd) as m:
            check("esp32s3fn16r8@/>" in ANSI.sub(b"", m.log).decode("latin1"), "boots to the shell")
            out = m.run("ls /dev")
            for node in ("psram", "dmflashx", "dmuartx", "tty0", "dmdma0", "dmlcdtft0"):
                check(node in out, f"/dev/{node} exists", out)
            out = m.run("mklittlefs /dev/dmflashx/ext", 120)
            check("done" in out, "mklittlefs formats /ext", out)
            m.run("mount -t dmlittlefs -o device=/dev/dmflashx/ext /ext")
            ok, said = upload_ext(m, ext)
            check(ok, "build/ext is sent to /ext with ymodem", said)
        with Machine(qemu, flash, efuse, sd) as m:
            out = wait_for(m, "ls /dev", "dmsdio0", 240)
            for node in ("dmspix", "dmgpio0"):      # the nodes of one scan come one after another: the test waits for each
                out = wait_for(m, "ls /dev", node, 60)
            for node in ("dmspix", "dmgpio0", "dmsdio0"):
                check(node in out, f"/dev/{node} exists (a module of /ext)", out)
            out = wait_for(m, "ls /dev/dmsdio0", "0  ")
            check(re.search(r"^0 ", out, re.M) is not None, "the SD card is found (/dev/dmsdio0/0)", out)
            if failed:
                dump_log(m, "SD")
            out = m.run("ps")
            check("dmell" in out, "ps lists the shell", out)
            out = m.run("mkfatfs -t fat32 /dev/dmsdio0/0", 240)
            check("done" in out, "mkfatfs formats the SD card", out)
        with Machine(qemu, flash, efuse, sd) as m:
            wait_for(m, "ls /dev", "dmsdio0", 240)
            m.run("write /ext/c.txt hello")
            out = m.run("cat /ext/c.txt")
            check("hello" in out, "the file written to /ext reads back", out)
            out = wait_for(m, "ls /mnt", "dmsdio0_0p1")
            check("dmsdio0_0p1" in out, "the SD card is mounted by automount", out)
            m.run("write /mnt/dmsdio0_0p1/a.txt hello_sd", 60)
            out = m.run("cat /mnt/dmsdio0_0p1/a.txt", 60)
            check("hello_sd" in out, "the file written to the SD card reads back", out)
        with Machine(qemu, flash, efuse, sd) as m:
            wait_for(m, "ls /dev", "dmsdio0", 240)
            out = m.run("cat /ext/c.txt")
            check("hello" in out, "the file in /ext survives the restart", out)
            wait_for(m, "ls /mnt", "dmsdio0_0p1")
            out = m.run("cat /mnt/dmsdio0_0p1/a.txt", 60)
            check("hello_sd" in out, "the file on the SD card survives the restart", out)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    sys.exit(1 if failed else 0)


main()
