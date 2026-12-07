#!/usr/bin/env python3
import json
from pathlib import Path
import socket
import sys

name, command = sys.argv[1:3]
socket_path = Path(__file__).resolve().parent / "logs" / f"{name}.qmp"
with socket.socket(socket.AF_UNIX) as connection:
    connection.settimeout(10)
    connection.connect(str(socket_path))
    stream = connection.makefile("rwb")
    print(json.loads(stream.readline()))
    for req in [
        {"execute": "qmp_capabilities"},
        {"execute": command, "arguments": json.loads(sys.argv[3]) if len(sys.argv) > 3 else {}},
    ]:
        stream.write(json.dumps(req).encode() + b"\n")
        stream.flush()
        while True:
            result = json.loads(stream.readline())
            if "event" not in result:
                print(result)
                if "error" in result:
                    sys.exit(1)
                break
