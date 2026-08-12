#!/usr/bin/env python3

import math
import random
import socket
import time


def main():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sample_rate_hz = 20.0
    breath_bpm = 14.0
    heart_bpm = 72.0
    phase = 0.0
    packet = 0

    while True:
        packet += 1
        values = []
        for _ in range(4):
            phase += 2.0 * math.pi * (breath_bpm / 60.0) / sample_rate_hz
            displacement = 0.08 * math.sin(phase) + random.uniform(-0.004, 0.004)
            values.append(displacement)

        if packet % 8 == 0:
            z = 2.6 if (packet // 8) % 2 else -2.4
            payload_text = f"x=0.35,y=2.20,z={z:.2f},hr={heart_bpm:.1f},conf=0.82"
        else:
            payload_text = ",".join(f"{value:.5f}" for value in values) + f",hr={heart_bpm:.1f},conf=0.82"

        payload = payload_text.encode("utf-8")
        sock.sendto(payload, ("127.0.0.1", 5600))
        time.sleep(len(values) / sample_rate_hz)


if __name__ == "__main__":
    main()
