#!/usr/bin/env python3
"""Play Card Maker on the device over serial, as a very simple player, to test it.

Invents a game, prints the rules, then plays hands: the first legal card in hand,
hearts when a wild card asks for a suit, draw or pass when stuck.

    python3 -u tools/serial_play.py /dev/cu.usbmodem1101 [hands]
"""
import re
import sys
import time

import serial


def main():
    port = sys.argv[1]
    hands = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    s = serial.Serial(port, 115200, timeout=0.2)
    time.sleep(2)
    s.read(100000)

    def cmd(c, wait):
        s.write((c + "\n").encode())
        time.sleep(wait)
        return s.read(100000).decode(errors="replace")

    out = cmd("invent", 1)
    while "kept after" not in out or not re.search(r"(One hand decides it|First to \d+ \w+)\.", out):
        out += s.read(100000).decode(errors="replace")
    print(out[out.find("kept after"):].strip(), "\n")
    print(cmd("start", 1).strip())
    played, turns = 0, 0
    while played < hands and turns < 300:
        out = cmd("hand", 1.5)           # the device may be thinking: give it time
        for l in out.splitlines():
            if l.strip() and not l.startswith("your hand"):
                print(l)
        if " over:" in out:
            played += 1
            if played < hands:
                print(cmd("next", 1).strip())
            continue
        m = re.search(r"your hand:.*", out)
        if not m:
            continue
        print(">", m.group(0))
        turns += 1
        n = len(re.findall(r" \d+:", m.group(0)))
        for i in range(n):
            r = cmd(f"play {i}", 0.5)
            if "can't play" in r:
                continue
            if "choose a suit" in r:   # a wild card: name a suit
                r += cmd("suit hearts", 0.5)
            break
        else:
            r = cmd("draw", 0.8)
        print(r.strip())
        if " over:" in r:
            played += 1
            if played < hands:
                print(cmd("next", 1).strip())


if __name__ == "__main__":
    main()
