#!/usr/bin/env python3
"""How far each click of fake_snapserver.py was heard from its time: the client
log's "click heard=" against the server log's stream epoch plus the buffer."""
import re
import sys

BUFFER_S = 1.0  # the fake server's default


def main(client_path, server_path):
    with open(server_path) as file:
        epoch = float(re.search(r"stream epoch=([\d.]+)", file.read()).group(1))
    with open(client_path) as file:
        heard = [float(t) for t in re.findall(r"click heard=([\d.]+)", file.read())]
    errors = []
    for at in heard:
        off = (at - epoch - BUFFER_S) % 1.0
        errors.append((off - 1.0 if off > 0.5 else off) * 1000)
    if not errors:
        print(f"{client_path}: no clicks")
        return 1
    print(f"clicks={len(errors)} worst_ms={max(map(abs, errors)):.3f}")
    print("ms:", " ".join(f"{e:.2f}" for e in errors))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2]))
