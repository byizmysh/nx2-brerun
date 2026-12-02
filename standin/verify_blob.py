#!/usr/bin/env python3
"""Verify the unchanged standin module shipped by nx2-flow v0.6.4."""
import hashlib
from pathlib import Path
import sys

EXPECTED_SHA256 = "2b3b354016a0ecd265067edc8981f7dff1edcb3147e50c6ce8b2486e52f92b3c"
EXPECTED_SIZE = 24061


def verify(path):
    data = Path(path).read_bytes()
    if len(data) != EXPECTED_SIZE or hashlib.sha256(data).hexdigest() != EXPECTED_SHA256:
        raise ValueError("standin.nso differs from the original nx2-flow v0.6.4 release module")
    return data


if __name__ == "__main__":
    try:
        verify(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).with_name("standin.nso"))
    except (OSError, ValueError) as error:
        sys.exit(str(error))
    print("Verified unchanged nx2-flow v0.6.4 standin.nso (24061 bytes)")
