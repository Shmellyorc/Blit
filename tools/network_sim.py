#!/usr/bin/env python3
"""Add latency, jitter and loss between local UDP game clients and a server."""

import argparse
from contextlib import ExitStack, contextmanager
import heapq
import random
import selectors
import socket
import time


LOOPBACK = "127.0.0.1"
QUEUE_PACKETS = 1024
QUEUE_BYTES = 4 * 1024 * 1024


class Relay:
    def __init__(self, selector, target, latency, jitter, loss, seed):
        self.selector = selector
        self.target = (LOOPBACK, target)
        self.latency = latency
        self.jitter = jitter
        self.loss = loss
        self.random = random.Random(seed)
        self.pending = []
        self.queued_bytes = 0
        self.sequence = 0
        self.forwarded = 0
        self.dropped = 0
        self.overflow = 0

    def ports(self):
        return [key.fileobj.getsockname()[1] for key in self.selector.get_map().values()]

    def receive(self, endpoint, link):
        try:
            data, sender = endpoint.recvfrom(65535)
        except (BlockingIOError, ConnectionResetError):
            return
        if sender == self.target:
            destination = link[0]
        elif sender[0] == LOOPBACK and link[0] in (None, sender):
            link[0] = sender
            destination = self.target
        else:
            return
        if destination is None:
            return
        if self.random.random() < self.loss:
            self.dropped += 1
            return
        if len(self.pending) >= QUEUE_PACKETS or self.queued_bytes + len(data) > QUEUE_BYTES:
            self.overflow += 1
            return
        delay = max(0, self.latency + self.random.uniform(-self.jitter, self.jitter))
        self.sequence += 1
        heapq.heappush(self.pending, (time.monotonic() + delay, self.sequence, endpoint, destination, data))
        self.queued_bytes += len(data)

    def service(self, stop):
        while not stop():
            now = time.monotonic()
            while self.pending and self.pending[0][0] <= now:
                _, _, endpoint, destination, data = heapq.heappop(self.pending)
                self.queued_bytes -= len(data)
                try:
                    endpoint.sendto(data, destination)
                    self.forwarded += 1
                except (BlockingIOError, ConnectionResetError):
                    self.overflow += 1
            wait = min(0.05, max(0, self.pending[0][0] - time.monotonic())) if self.pending else 0.05
            for key, _ in self.selector.select(wait):
                self.receive(key.fileobj, key.data)


@contextmanager
def local_relay(target, *, links=1, latency=0, jitter=0, loss=0, seed=0):
    if not (1 <= target <= 65535 and 1 <= links <= 32):
        raise ValueError("server port must be 1..65535 and links must be 1..32")
    if not (0 <= latency <= 2 and 0 <= jitter <= 2 and 0 <= loss <= 1):
        raise ValueError("latency and jitter must be 0..2 seconds and loss 0..1")
    with ExitStack() as resources:
        selector = resources.enter_context(selectors.DefaultSelector())
        for _ in range(links):
            endpoint = resources.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
            endpoint.bind((LOOPBACK, 0))
            endpoint.setblocking(False)
            selector.register(endpoint, selectors.EVENT_READ, [None])
        yield Relay(selector, target, latency, jitter, loss, seed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("server_port", type=int, help="port of the local UDP server")
    parser.add_argument("--links", type=int, default=1, help="number of independent client endpoints (1–32)")
    parser.add_argument("--latency-ms", type=float, default=0, help="one-way delay in milliseconds (0–2000)")
    parser.add_argument("--jitter-ms", type=float, default=0, help="uniform delay variation in milliseconds (0–2000)")
    parser.add_argument("--loss", type=float, default=0, help="fraction of datagrams to drop (0–1)")
    parser.add_argument("--seed", type=int, default=0, help="random seed for jitter and loss")
    options = parser.parse_args()
    try:
        with local_relay(options.server_port, links=options.links, latency=options.latency_ms / 1000,
                         jitter=options.jitter_ms / 1000, loss=options.loss, seed=options.seed) as relay:
            for port in relay.ports():
                print(f"{LOOPBACK}:{port}", flush=True)
            try:
                relay.service(lambda: False)
            except KeyboardInterrupt:
                print(f"forwarded {relay.forwarded}, dropped {relay.dropped}, queue drops {relay.overflow}")
    except ValueError as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
