#!/usr/bin/env python3

import math
import random
import socket
import time


def main():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    phase = 0.0

    while True:
        phase += 0.08
        values = []
        for index in range(64):
            motion = math.sin(phase + index * 0.21) * 3.0
            noise = random.uniform(-0.45, 0.45)
            values.append(24.0 + motion + noise)

        payload = ",".join(f"{value:.3f}" for value in values).encode("utf-8")
        sock.sendto(payload, ("127.0.0.1", 5500))
        time.sleep(0.05)


if __name__ == "__main__":
    main()
