#!/usr/bin/env python3
"""Print UDP log lines broadcast by the PS3 port (default port 18194)."""
import socket
import sys

port = int(sys.argv[1]) if len(sys.argv) > 1 else 18194
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("", port))
print(f"listening on UDP {port}", flush=True)
while True:
    data, addr = s.recvfrom(2048)
    sys.stdout.write(f"[{addr[0]}] {data.decode('utf-8', 'replace')}")
    sys.stdout.flush()
