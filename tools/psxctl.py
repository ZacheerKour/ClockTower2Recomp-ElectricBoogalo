#!/usr/bin/env python3
"""Tiny client for the PSXRecomp TCP debug server (development builds only).

Usage examples:
  python tools/psxctl.py ping
  python tools/psxctl.py screenshot path=/tmp/shot.png
  python tools/psxctl.py press button=start frames=4
  python tools/psxctl.py read_ram addr=0x80010000 len=64

Arguments are key=value pairs; values that look like integers (decimal or 0x..)
are sent as numbers. Prints the JSON reply. Set PSX_DEBUG_PORT to change the
port (default 4370).
"""
import json
import os
import socket
import sys


def _value(text):
    try:
        return int(text, 0)
    except ValueError:
        if text in ("true", "false"):
            return text == "true"
        return text


class Client:
    """The server answers one request per connection, so each call connects."""

    def __init__(self, port=None, host="127.0.0.1", timeout=60.0):
        self.address = (host, int(port or os.environ.get("PSX_DEBUG_PORT", 4370)))
        self.timeout = timeout
        self.next_id = 1

    def call(self, cmd, **params):
        request = dict(id=self.next_id, cmd=cmd, **params)
        self.next_id += 1
        with socket.create_connection(self.address, timeout=self.timeout) as sock:
            stream = sock.makefile("rwb")
            stream.write((json.dumps(request) + "\n").encode())
            stream.flush()
            while True:
                line = stream.readline()
                if not line:
                    raise ConnectionError("debug server closed the connection")
                reply = json.loads(line)
                if reply.get("id") in (request["id"], 0, None):
                    return reply

    def close(self):
        pass


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    params = {}
    for arg in argv[2:]:
        key, _, value = arg.partition("=")
        params[key] = _value(value)
    client = Client()
    print(json.dumps(client.call(argv[1], **params), indent=1))
    client.close()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
