#!/usr/bin/env python3
"""Upload the locally built SMM2 eboot to the title folder over PS5 FTP."""

import argparse
from ftplib import FTP
import os
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("eboot", type=Path, help="built eboot.bin")
    parser.add_argument("--host", default=os.environ.get("PS5_HOST", "192.168.1.177"))
    parser.add_argument("--port", type=int, default=int(os.environ.get("FTP_PORT", "2121")))
    parser.add_argument("--title", default="PPSA99015")
    args = parser.parse_args()

    size = args.eboot.stat().st_size
    remote = f"/data/homebrew/{args.title}/eboot.bin"
    staged = remote + ".upload"
    with FTP() as ftp:
        ftp.connect(args.host, args.port, timeout=60)
        ftp.login()
        ftp.voidcmd("TYPE I")
        with args.eboot.open("rb") as stream:
            ftp.storbinary(f"STOR {staged}", stream, blocksize=1024 * 1024)
        staged_size = ftp.size(staged)
        if staged_size != size:
            raise RuntimeError(f"staged size mismatch: local={size} remote={staged_size}")
        try:
            ftp.delete(remote)
        except Exception:
            pass
        ftp.rename(staged, remote)
        final_size = ftp.size(remote)
        if final_size < size:
            raise RuntimeError(f"final remote file shorter than local: local={size} remote={final_size}")
        print(f"uploaded {remote}: local={size} staged={staged_size} stored={final_size}")


if __name__ == "__main__":
    main()
