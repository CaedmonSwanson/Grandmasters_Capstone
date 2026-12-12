#!/usr/bin/env python3
"""Ask for the Pi's login password and stage its hash on the boot partition.

  python3 make_user.py [/Volumes/bootfs]

Writes ece453-user.txt containing only a SHA-512 crypt hash ($6$...), which the
first-boot installer hands to Raspberry Pi OS and then deletes. The password
itself is never written anywhere or shown.

Optional: without this step stage_card.py stages a login whose password nobody
knows (unknown_hash below), and the user sets one on the Pi with
`sudo passwd capstone`.
"""
import getpass
import hashlib
import os
import sys

ALPHABET = './0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz'


def sha512_crypt(password, salt, rounds=5000):
    """glibc's SHA-512 crypt (Drepper), default 5000 rounds."""
    pw = password.encode()
    sl = salt.encode()[:16]
    b = hashlib.sha512(pw + sl + pw).digest()
    a = hashlib.sha512(pw + sl)
    for i in range(len(pw) // 64):
        a.update(b)
    a.update(b[:len(pw) % 64])
    n = len(pw)
    while n:
        a.update(b if n & 1 else pw)
        n >>= 1
    a = a.digest()
    dp = hashlib.sha512(pw * len(pw)).digest()
    p = (dp * (len(pw) // 64 + 1))[:len(pw)]
    ds = hashlib.sha512(sl * (16 + a[0])).digest()
    s = (ds * (len(sl) // 64 + 1))[:len(sl)]
    c = a
    for i in range(rounds):
        h = hashlib.sha512()
        h.update(p if i & 1 else c)
        if i % 3:
            h.update(s)
        if i % 7:
            h.update(p)
        h.update(c if i & 1 else p)
        c = h.digest()
    order = [(0, 21, 42), (22, 43, 1), (44, 2, 23), (3, 24, 45), (25, 46, 4), (47, 5, 26), (6, 27, 48),
             (28, 49, 7), (50, 8, 29), (9, 30, 51), (31, 52, 10), (53, 11, 32), (12, 33, 54), (34, 55, 13),
             (56, 14, 35), (15, 36, 57), (37, 58, 16), (59, 17, 38), (18, 39, 60), (40, 61, 19), (62, 20, 41)]
    out = ''
    for x, y, z in order:
        v = (c[x] << 16) | (c[y] << 8) | c[z]
        for _ in range(4):
            out += ALPHABET[v & 63]
            v >>= 6
    v = c[63]
    for _ in range(2):
        out += ALPHABET[v & 63]
        v >>= 6
    return '$6$' + sl.decode() + '$' + out


def unknown_hash():
    """The hash of a random password that is thrown away at once.

    For a card made without anyone at the keyboard (stage_card.py uses it when no
    password was staged): the account works through the desktop's autologin, SSH
    keys and password-free sudo, and `sudo passwd capstone` on the Pi sets a real
    password whenever the user wants one."""
    password = ''.join(ALPHABET[b & 63] for b in os.urandom(32))
    salt = ''.join(ALPHABET[b & 63] for b in os.urandom(16))
    return sha512_crypt(password, salt)


def self_test():
    # Test vector from the SHA-crypt specification.
    expected = '$6$saltstring$svn8UoSVapNtMuq1ukKS4tPQd8iKwSMHWjl/O817G3uBnIFNjnQJuesI68u4OTLiBFdcbYEdFCoEOfaS35inz1'
    return sha512_crypt('Hello world!', 'saltstring') == expected


def main():
    if '--self-test' in sys.argv:
        print('SHA-512 crypt self-test:', 'PASS' if self_test() else 'FAIL')
        return 0 if self_test() else 1
    if not self_test():
        sys.exit('Internal check failed; not writing anything.')
    boot = sys.argv[1] if len(sys.argv) > 1 else '/Volumes/bootfs'
    if not os.path.isfile(os.path.join(boot, 'cmdline.txt')):
        sys.exit('No Raspberry Pi boot partition at ' + boot)
    print('Choose the login password for user "capstone" on the Pi 3B+ (used for the desktop, sudo and SSH).')
    first = getpass.getpass('Password: ')
    if len(first) < 4:
        sys.exit('Too short; nothing written.')
    if getpass.getpass('Again:    ') != first:
        sys.exit('The two entries differ; nothing written.')
    salt = ''.join(ALPHABET[b & 63] for b in os.urandom(16))
    with open(os.path.join(boot, 'ece453-user.txt'), 'w') as handle:
        handle.write(sha512_crypt(first, salt) + '\n')
    print('Done: password hash staged on', boot)
    return 0


if __name__ == '__main__':
    sys.exit(main())
