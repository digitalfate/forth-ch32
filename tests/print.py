# print.py port - a master reads a long file at the console and asks for a register while the
# text waits for it. The register must answer at once, the text must be whole
import socket
import struct
import sys

line = socket.create_connection(("127.0.0.1", int(sys.argv[1])), 10)


def read(n):
    data = b""
    while len(data) < n:
        part = line.recv(n - len(data))
        if not part:
            sys.exit("no answer")
        data += part
    return data


def ask(pdu):
    line.sendall(struct.pack(">HHHB", 1, 0, len(pdu) + 1, 1) + pdu)
    return read(struct.unpack(">HHHB", read(7))[2] - 1)


def term(number, keys=b""):
    return ask(bytes([0x41, 1 + len(keys), number]) + keys)


number, text, values = 1, b"", []
term(0)
while len(term(number)) > 5:                    # what was there before
    number += 1
number += 1
term(number, b"CAT [1,2]install.fs\n")
while True:
    number = number % 255 + 1
    answer = term(number)
    text += answer[5:]
    if len(answer) == 5 and answer[4] & 1:
        break
    values.append(ask(struct.pack(">BHH", 3, 77 * 256 + 1, 1)))
source = open("lib/install.fs", "rb").read()
print("the text is", "whole" if source in text else "broken")
print("answers of the register:", sorted({v.hex() for v in values}))
print("enough of them:", len(values) > 50)
