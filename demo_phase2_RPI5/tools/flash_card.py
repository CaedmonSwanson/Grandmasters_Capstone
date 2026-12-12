#!/usr/bin/env python3
"""Write a Raspberry Pi OS image to the microSD card in this Mac's card reader.

  python3 tools/flash_card.py IMAGE.img.xz [/dev/disk4]

The first step of making a Pi's system card; tools/stage_card.py is the second.
The card is checked before anything is written: it must be a removable Secure
Digital card of a sensible size, never a hard disk. The image is unpacked while
it is written, in 4 MiB blocks to the raw device, then the card is read back and
compared with the image by SHA-256. At the end the card's boot partition is
mounted again (/Volumes/bootfs), ready for stage_card.py.

Writing a raw device needs permission. Once per card insertion the user runs:
  sudo chmod o+rw /dev/disk4 /dev/rdisk4
(the permission resets when the card is ejected). Everything on the card is
replaced. Development-machine tool: it is not needed on either Pi.
"""
import hashlib
import lzma
import os
import plistlib
import subprocess
import sys
import time

BLOCK = 4 << 20


def disk_info(device):
    out = subprocess.run(['diskutil', 'info', '-plist', device], capture_output=True, check=True).stdout
    return plistlib.loads(out)


def check_card(device):
    """Refuse anything that is not a whole, removable SD card of 4 to 300 GB."""
    info = disk_info(device)
    size = info.get('TotalSize', 0)
    problems = []
    if not info.get('WholeDisk'):
        problems.append('not a whole disk')
    if info.get('BusProtocol') != 'Secure Digital':
        problems.append('bus is %r, not Secure Digital' % info.get('BusProtocol'))
    if not (info.get('RemovableMedia') or info.get('Removable') or info.get('RemovableMediaOrExternalDevice')):
        problems.append('not removable')
    if not 4e9 <= size <= 300e9:
        problems.append('size %.1f GB is outside 4-300 GB' % (size / 1e9))
    if problems:
        sys.exit('%s does not look like a microSD card (%s); nothing written.' % (device, ', '.join(problems)))
    return size


def copy(image, raw):
    """Unpack the image onto the raw device; return (bytes written, their SHA-256)."""
    digest = hashlib.sha256()
    total = 0
    started = time.time()
    fd = os.open(raw, os.O_WRONLY)
    try:
        with lzma.open(image, 'rb') as source:
            while True:
                block = source.read(BLOCK)
                if not block:
                    break
                if len(block) % 512:                      # the raw device takes whole sectors
                    block += bytes(512 - len(block) % 512)
                view = memoryview(block)
                while view:
                    view = view[os.write(fd, view):]
                digest.update(block)
                total += len(block)
                if total % (256 << 20) == 0:
                    print('  written %.2f GB (%.0f MB/s)' % (total / 1e9, total / 1e6 / (time.time() - started)), flush=True)
    finally:
        os.close(fd)
    return total, digest.hexdigest()


def read_back(raw, total):
    digest = hashlib.sha256()
    left = total
    fd = os.open(raw, os.O_RDONLY)
    try:
        while left:
            block = os.read(fd, min(BLOCK, left))
            if not block:
                break
            digest.update(block)
            left -= len(block)
    finally:
        os.close(fd)
    return digest.hexdigest() if left == 0 else None


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    image = sys.argv[1]
    device = sys.argv[2] if len(sys.argv) == 3 else '/dev/disk4'
    raw = device.replace('/dev/disk', '/dev/rdisk')
    if not os.path.isfile(image):
        sys.exit('No image at ' + image)
    size = check_card(device)
    if not os.access(raw, os.W_OK):
        sys.exit('No permission to write %s. Run once:  sudo chmod o+rw %s %s' % (raw, device, raw))
    print('Card: %s, %.1f GB. Everything on it will be replaced.' % (device, size / 1e9), flush=True)
    subprocess.run(['diskutil', 'unmountDisk', device], check=True)
    total, written = copy(image, raw)
    if total > size:
        sys.exit('The image (%.1f GB) is larger than the card.' % (total / 1e9))
    print('Written %.2f GB. Reading it back...' % (total / 1e9), flush=True)
    if read_back(raw, total) != written:
        sys.exit('The card does not read back what was written: a bad card or reader. Do not use it.')
    print('Verified: the card matches the image (sha256 %s...).' % written[:16], flush=True)
    subprocess.run(['diskutil', 'mountDisk', device], check=False)
    return 0


if __name__ == '__main__':
    sys.exit(main())
