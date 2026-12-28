#!/usr/bin/env python3
"""rtu_bridge.py port[,port...] link [every] - a board on a serial port for the tests of fcl

Makes a pseudo terminal with the name link, takes Modbus RTU frames from it and gives them to
./vm -l port as Modbus TCP. Every answer number `every` is spoiled or lost, 0 = none, but only
if the request may be repeated without harm. The first answer to the end of an image is always
lost then: the VM works already when fcl asks again. Several ports are several boards on one line, their
answers to MB_NODE_FIND are one byte each. See rtu.sh
"""
import os
import select
import socket
import sys
import tty

PAUSE = 0.005                                   # ends a frame
ANSWER = 5.0

FN_READ = 0x03
FN_TERMINAL = 0x41
FN_IMAGE = 0x42
IMAGE_WRITE = 2
IMAGE_END = 3
FN_NODE = 0x44
NODE_FIND = 0
ANY = 248
NO_DEVICE = 0x0B


def crc16(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = crc >> 1 ^ 0xA001 if crc & 1 else crc >> 1
    return bytes((crc & 0xFF, crc >> 8))


def read_exact(sock, size):
    data = b""
    while len(data) < size:
        part = sock.recv(size - len(data))
        if not part:
            raise OSError("closed")
        data += part
    return data


class Device:
    """The VM behind its socket. It may restart, then the connection is made again"""

    def __init__(self, port):
        self.port = port
        self.sock = None
        self.number = 0

    def ask_once(self, frame):
        if self.sock is None:
            self.sock = socket.create_connection(("127.0.0.1", self.port), ANSWER)
            self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.number = (self.number + 1) & 0xFFFF
        head = self.number.to_bytes(2, "big") + b"\0\0" + len(frame).to_bytes(2, "big")
        self.sock.sendall(head + frame)
        while True:
            head = read_exact(self.sock, 6)
            answer = read_exact(self.sock, int.from_bytes(head[4:6], "big"))
            if int.from_bytes(head[:2], "big") == self.number:
                return answer

    def ask(self, frame):
        """address and PDU, returns the same or None"""
        for _ in range(2):
            try:
                return self.ask_once(frame)
            except OSError:
                if self.sock is not None:
                    self.sock.close()
                self.sock = None
        return None


def is_harmless(frame):
    if frame[1] in (FN_READ, FN_TERMINAL):
        return True
    return frame[1] == FN_IMAGE and len(frame) > 2 and frame[2] == IMAGE_WRITE


def read_frame(master):
    frame = os.read(master, 512)
    while select.select([master], [], [], PAUSE)[0]:
        frame += os.read(master, 512)
    return frame


def ask_line(devices, frame):
    """What all the boards send together, None: nothing"""
    answers = [device.ask(frame) for device in devices]
    if len(devices) > 1 or frame[0] == ANY:
        answers = [a for a in answers if a and not (a[1] & 0x80 and a[2] == NO_DEVICE)]
    answers = [a for a in answers if a]
    if not answers:
        return None
    if frame[0] == ANY and frame[1:3] == bytes((FN_NODE, NODE_FIND)):
        return b"\0" * len(answers)
    if len(answers) > 1:                        # a collision
        return bytes(a & b for a, b in zip(*answers[:2])) + b"\0\0"
    return answers[0] + crc16(answers[0])


def main():
    devices = [Device(int(port)) for port in sys.argv[1].split(",")]
    link = sys.argv[2]
    every = int(sys.argv[3]) if len(sys.argv) > 3 else 0
    count = 0
    end_lost = False

    master, slave = os.openpty()                # slave stays open: the port is always there
    tty.setraw(slave)
    os.symlink(os.ttyname(slave), link)

    while True:
        frame = read_frame(master)
        if len(frame) < 4 or len(frame) > 137 or crc16(frame[:-2]) != frame[-2:]:
            print("bad frame:", frame.hex(" "), file=sys.stderr, flush=True)
            continue
        answer = ask_line(devices, frame[:-2])
        if answer is None:
            continue
        if every and not end_lost and frame[1:3] == bytes((FN_IMAGE, IMAGE_END)):
            end_lost = True
            print("the answer to the end of the image is lost", flush=True)
            continue
        if every and is_harmless(frame):
            count += 1
            if count % (2 * every) == 0:
                continue
            if count % every == 0:
                answer = answer[:-1] + bytes((answer[-1] ^ 0x10,))
        os.write(master, answer)


if __name__ == "__main__":
    main()
