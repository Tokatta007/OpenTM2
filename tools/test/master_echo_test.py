"""The master's ECHO (the connection test, Options > Online): the master started on 127.0.0.1, then pings: each answered
as ECHOED with the same bytes, nothing over MASTER_ECHO_BYTES answered, and no more than MASTER_ECHO_RATE a second from
one address. Build build/net-sim first (target tm2_master).

    python tools/test/master_echo_test.py"""
import os
import socket
import struct
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
BIN = REPO / 'build' / 'net-sim'
PORT = 47310
CH, ECHO, ECHOED, RATE = 0x53, 19, 20, 30

master = subprocess.Popen([str(BIN / 'tm2_master.exe'), str(PORT), str(REPO / 'build' / 'net-sim' / 'echo_test.db')],
                          env=dict(os.environ, TM2PC_NET_LOCAL='1'), stderr=subprocess.DEVNULL)
fails = []
try:
    time.sleep(0.5)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(0.5)

    def ask(data):
        s.sendto(data, ('127.0.0.1', PORT))
        try:
            return s.recvfrom(64)[0]
        except socket.timeout:
            return None

    # one ping: the same bytes back, as ECHOED
    p = bytes([CH, ECHO]) + struct.pack('<II', 7, 1234)
    got = ask(p)
    if got != bytes([CH, ECHOED]) + p[2:]:
        fails.append('a ping: %r' % got)
    # too long: no answer
    if ask(bytes([CH, ECHO]) + bytes(40)) is not None:
        fails.append('a long ping was answered')
    time.sleep(1.1)
    # a burst in one second: RATE answered at most
    s.settimeout(0.05)
    for i in range(60):
        s.sendto(bytes([CH, ECHO]) + struct.pack('<II', i, 0), ('127.0.0.1', PORT))
    n = 0
    end = time.time() + 0.5
    while time.time() < end:
        try:
            s.recvfrom(64)
            n += 1
        except socket.timeout:
            pass
    if not (RATE - 2 <= n <= RATE):
        fails.append('a burst of 60: %d answered (expected %d)' % (n, RATE))
    print('burst: %d of 60 answered' % n)
    # 20 a second for 3 seconds (the game's pace): every one answered
    s.settimeout(0.2)
    answered = 0
    for i in range(60):
        s.sendto(bytes([CH, ECHO]) + struct.pack('<II', 100 + i, 0), ('127.0.0.1', PORT))
        time.sleep(0.05)
        try:
            while True:
                s.settimeout(0.001)
                s.recvfrom(64)
                answered += 1
        except socket.timeout:
            pass
    time.sleep(0.2)
    try:
        while True:
            s.recvfrom(64)
            answered += 1
    except socket.timeout:
        pass
    if answered != 60:
        fails.append('20 a second: %d of 60 answered' % answered)
    print('20 a second: %d of 60 answered' % answered)
finally:
    master.kill()
print('FAIL: ' + '; '.join(fails) if fails else 'all ok')
sys.exit(1 if fails else 0)
