#!/usr/bin/env python3
"""Build the single-file PantallaEspejo-F6Pro.exe (SFX).

    python3 launcher/build_sfx.py <stub.exe> <paquete.zip> <salida.exe>

The output is: [stub.exe] + [paquete.zip] + [uint64 payload size LE] + b"F6PROZIP"
The stub (launcher/PantallaEspejo-SFX.c) finds the ZIP by that footer.
"""
import struct
import sys
from pathlib import Path

MAGIC = b"F6PROZIP"


def main() -> None:
    if len(sys.argv) != 4:
        print("Uso: build_sfx.py <stub.exe> <paquete.zip> <salida.exe>", file=sys.stderr)
        raise SystemExit(2)
    stub = Path(sys.argv[1]).read_bytes()
    payload = Path(sys.argv[2]).read_bytes()
    out = Path(sys.argv[3])
    footer = struct.pack("<Q", len(payload)) + MAGIC
    out.write_bytes(stub + payload + footer)
    print(f"{out}: stub {len(stub)} + zip {len(payload)} + footer {len(footer)}"
          f" = {out.stat().st_size} bytes")


if __name__ == "__main__":
    main()
