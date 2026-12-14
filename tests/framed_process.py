import json
import queue
import subprocess
import sys
import threading


class FramedProcess:
    def __init__(self, binary, *arguments):
        self.proc = subprocess.Popen([binary, *arguments], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.messages = queue.Queue()
        self.inbox = []
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()

    def __enter__(self):
        return self

    def __exit__(self, *failure):
        if self.proc.poll() is None:
            self.proc.kill()
        self.proc.wait(timeout=5)
        self.reader.join(timeout=5)
        if failure[0] and self.proc.stderr is not None:
            print(self.proc.stderr.read().decode(errors="replace"), file=sys.stderr)
        for pipe in (self.proc.stdin, self.proc.stdout, self.proc.stderr):
            pipe.close()

    def read(self):
        try:
            while True:
                line = self.proc.stdout.readline()
                if not line:
                    self.messages.put(EOFError("protocol subprocess closed output"))
                    return
                headers = {}
                while line != b"\r\n":
                    key, value = line.decode("ascii").rstrip("\r\n").split(":", 1)
                    headers[key.lower()] = value.strip()
                    line = self.proc.stdout.readline()
                length = int(headers["content-length"])
                payload = self.proc.stdout.read(length)
                assert len(payload) == length, (payload, length)
                self.messages.put(json.loads(payload))
        except BaseException as error:
            self.messages.put(error)

    def raw(self, body):
        frame = b"content-length: " + str(len(body)).encode() + b"\r\n\r\n" + body
        self.proc.stdin.write(frame)
        self.proc.stdin.flush()

    def receive(self, predicate):
        while True:
            for i, entry in enumerate(self.inbox):
                if predicate(entry):
                    return self.inbox.pop(i)
            message = self.messages.get(timeout=10)
            if isinstance(message, BaseException):
                raise message
            self.inbox.append(message)
