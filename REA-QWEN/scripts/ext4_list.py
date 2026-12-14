#!/usr/bin/env python3
"""List and extract files from an ext4 image using the Python 'ext4' library."""
import sys
from pathlib import Path

import ext4


def main():
    image = sys.argv[1]
    action = sys.argv[2] if len(sys.argv) > 2 else "list"
    target = sys.argv[3] if len(sys.argv) > 3 else "/"

    fh = open(image, "rb")
    vol = ext4.Volume(fh)
    print("Volume:", vol.name if hasattr(vol, "name") else "?")
    sb = vol.sb
    print("Block size:", sb.log_block_size, "Inodes:", sb.inodes_count,
          "Groups:", sb.groups_count)

    if action == "list":
        # Navigate to target
        parts = [p for p in target.split("/") if p]
        inode = vol.root_inode
        for part in parts:
            d = ext4.Directory(vol, inode)
            found = None
            for entry in d:
                if entry.name == part:
                    found = entry
                    break
            if found is None:
                print("NOT FOUND:", part, "in", target)
                return
            inode = found.inode
        d = ext4.Directory(vol, inode)
        for entry in d:
            mode = entry.mode
            kind = "DIR" if (mode & 0o170000) == 0o040000 else "FILE"
            print(f"  {entry.name}  inode={entry.inode}  size={entry.size}  {kind}")
    elif action == "find":
        # Recursive find by name substring
        needle = target.lower()
        def walk(inode, path, depth=0):
            if depth > 6:
                return
            try:
                d = ext4.Directory(vol, inode)
            except Exception:
                return
            for entry in d:
                if entry.name in (".", ".."):
                    continue
                p = path + "/" + entry.name
                if needle in entry.name.lower():
                    print(f"  FOUND: {p}  inode={entry.inode} size={entry.size}")
                if (entry.mode & 0o170000) == 0o040000:
                    walk(entry.inode, p, depth + 1)
        walk(vol.root_inode, "")
    elif action == "cat":
        parts = [p for p in target.split("/") if p]
        inode = vol.root_inode
        for part in parts:
            d = ext4.Directory(vol, inode)
            for entry in d:
                if entry.name == part:
                    inode = entry.inode
                    break
        f = ext4.File(vol, inode)
        data = f.read()
        sys.stdout.buffer.write(data)


if __name__ == "__main__":
    main()
