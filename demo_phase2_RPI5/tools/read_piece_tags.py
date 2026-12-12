#!/usr/bin/env python3
"""Read the RFID tag on every square of the chessboard; with --start, make the fixed piece table.

  python3 tools/read_piece_tags.py                 list every square: tag, UID, the board's binding
  python3 tools/read_piece_tags.py --start OUT.tsv  the pieces stand in the standard start position:
                                                    write the table UID -> piece (32 lines) to OUT.tsv

The game identifies every piece by this fixed table (visual_lab/play/piece_tags.tsv), so a piece
is never mistaken for another, whatever position it was first seen in. Make the table once, with
the pieces in the start position, and again only when a tag is replaced.

How: through the input board's USB serial port (visual_lab/board_io/PROTOCOL.txt, protocol 2):
the chessboard's GET_SQUARE command ("CB 09 <square>") answers "@CB 85 <15 bytes>": square,
status (0 empty, 1 tag, 2 error, 3 no reader), the piece the board has bound to that tag, the
UID's length and the UID (software/chessboard/docs/packet.md). Every square is asked three
times; a square must give the same UID every time. Only one program may use the port: stop the
show or play mode first (make stop). Python standard library only.
"""
import argparse
import glob
import os
import select
import sys
import termios
import time

START = 'RNBQKBNR' + 'P' * 8 + '.' * 32 + 'p' * 8 + 'rnbqkbnr'   # a1..h1, a2..h2, ..., a8..h8
CODES = {'P': 1, 'N': 2, 'B': 3, 'R': 4, 'Q': 5, 'K': 6}            # chess.h; black adds 8
NAMES = {1: 'pawn', 2: 'knight', 3: 'bishop', 4: 'rook', 5: 'queen', 6: 'king'}
UNKNOWN = 7                                                       # a tag the board has no piece bound to


def square_name(sq):
    return 'abcdefgh'[sq % 8] + str(sq // 8 + 1)


def piece_name(code):
    if not code:
        return '-'
    if code & 7 == UNKNOWN:
        return 'not bound'
    return ('black ' if code & 8 else 'white ') + NAMES.get(code & 7, '?')


def find_port():
    for pattern in ('/dev/serial/by-id/*KitProg3*-if02', '/dev/ttyACM0', '/dev/cu.usbmodem*'):
        found = sorted(glob.glob(pattern))
        if found:
            return found[0]
    sys.exit('No input board port found (is its USB cable in?)')


class Port:
    def __init__(self, path):
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        attrs = termios.tcgetattr(self.fd)
        attrs[0] = 0                                  # iflag: raw
        attrs[1] = 0                                  # oflag
        attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        attrs[3] = 0                                  # lflag: no echo, no canonical mode
        attrs[4] = attrs[5] = termios.B115200
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        termios.tcflush(self.fd, termios.TCIOFLUSH)
        self.buffer = b''

    def send(self, line):
        os.write(self.fd, (line + '\n').encode())

    def lines(self, seconds):
        """Every line that arrives within the given time."""
        end = time.time() + seconds
        while time.time() < end:
            ready, _, _ = select.select([self.fd], [], [], max(0.0, end - time.time()))
            if not ready:
                continue
            try:
                self.buffer += os.read(self.fd, 4096)
            except BlockingIOError:
                continue
            while b'\n' in self.buffer:
                raw, self.buffer = self.buffer.split(b'\n', 1)
                yield raw.decode('ascii', 'replace').strip()


def ask_square(port, sq, tries=3):
    """(status, piece, uid hex) of one square, or None."""
    for _ in range(tries):
        port.send('CB 09 %02X' % sq)
        for line in port.lines(1.2):
            parts = line.split()
            if len(parts) >= 3 and parts[0] == '@CB' and parts[1] == '85':
                data = bytes.fromhex(parts[2])
                if len(data) >= 14 and data[0] == sq:
                    status, piece, length = data[1], data[2], data[3]
                    return status, piece, data[4:4 + min(length, 10)].hex().upper()
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--port', default=None)
    parser.add_argument('--start', metavar='OUT.tsv', help='the pieces stand in the start position: write the table')
    args = parser.parse_args()
    port = Port(args.port or find_port())
    port.send('?')
    online = False
    for line in port.lines(3.0):
        if line.startswith('@CBLINK 1'):
            online = True
            break
    if not online:
        sys.exit('The chessboard does not answer through the input board (no "@CBLINK 1"). Is it powered?')
    seen = {}
    for sq in range(64):
        reads = [ask_square(port, sq) for _ in range(3)]
        if any(r is None for r in reads):
            sys.exit('Square %s did not answer.' % square_name(sq))
        uids = {r[2] for r in reads}
        if len(uids) != 1:
            sys.exit('Square %s gave different UIDs: %s' % (square_name(sq), ' '.join(sorted(uids))))
        seen[sq] = reads[0]
    tags = {sq: r for sq, r in seen.items() if r[0] == 1 and r[2]}
    for sq in range(64):
        status, piece, uid = seen[sq]
        if status != 0:
            print('%s  status %d  uid %-20s  the board binds it to: %s' % (square_name(sq), status, uid or '-', piece_name(piece)))
    print('%d squares hold a tag.' % len(tags))
    if not args.start:
        return 0
    problems = []
    for sq in range(64):
        want = START[sq] != '.'
        if want and sq not in tags:
            problems.append('%s: no tag read (a %s belongs here)' % (square_name(sq), START[sq]))
        if not want and sq in tags:
            problems.append('%s: a tag on a square that is empty in the start position' % square_name(sq))
    uids = [r[2] for r in tags.values()]
    if len(set(uids)) != len(uids):
        problems.append('two squares gave the same UID')
    if problems:
        sys.exit('Not the start position, so no table was written:\n  ' + '\n  '.join(problems))
    rows = []
    for sq in sorted(tags):
        letter = START[sq]
        code = CODES[letter.upper()] | (8 if letter.islower() else 0)
        rows.append('%s\t%d\t%s\t%s' % (tags[sq][2], code, piece_name(code), square_name(sq)))
    with open(args.start, 'w') as f:
        f.write('# The fixed piece table: every piece\'s RFID tag UID and the piece it is.\n')
        f.write('# Read from the board in the start position on %s by tools/read_piece_tags.py --start.\n' % time.strftime('%Y-%m-%d %H:%M'))
        f.write('# uid<TAB>piece code (chess.h: 1 pawn .. 6 king, +8 black)<TAB>piece<TAB>its square in the start position\n')
        f.write('\n'.join(rows) + '\n')
    print('Wrote %d tags to %s' % (len(rows), args.start))
    return 0


if __name__ == '__main__':
    sys.exit(main())
