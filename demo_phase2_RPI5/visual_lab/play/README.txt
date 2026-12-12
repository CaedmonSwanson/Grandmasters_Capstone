PLAY MODE (V1): a person plays the bot on the real chessboard

What it does
  The Pi 5 holds the game. The chessboard reads the pieces' RFID tags and lights the square
  LEDs; the input board passes everything between them (a UART link to the chessboard, USB
  serial to the Pi) and has the GO button, its lamp and the four 7-segment digits.
  - NEW GAME (CRT): choose your colour, your clock (30 min by default, or none) and the bot's
    thinking time (10 s by default, up to 99 s). The board is read and shown, and START plays
    whatever it shows: the start position as a new game (White moves first), any other
    position with you to move. A position that cannot be played (a king missing, a pawn on
    the first or last rank, the side not to move in check, no legal move) is named on the
    CRT and START stays off. A position close to the start (up to 6 squares differ) has its
    differences named ("d1 holds the king (start: queen), e1 the queen (start: king)"), so a
    mix-up is seen before the game.
  - Every piece is known by its RFID tag, from the fixed table piece_tags.tsv (UID -> piece),
    never from where it stands: a king set up on the queen's square is still the king. When
    the chessboard comes online or restarts, the Pi reads the UID on every occupied square
    (GET_SQUARE) and binds each one to the table's piece (CALIBRATE, every old binding
    cleared); a piece put down later whose tag the chessboard does not know is read and bound
    the same way. A tag not in the table is named on the CRT ("e4: a tag that is not in the
    piece table") and START stays off, as it does while tags are being read. READ TAGS
    reads every tag again. A new set of pieces, or a replaced tag: make the table again with
    tools/read_piece_tags.py --start (the pieces in the start position; see its header).
  - Your turn: your clock runs (minutes.seconds on the digits). Lift a piece: its square turns
    red. Put it down: a legal move lights its path in green, square by square over 0.5 s, then
    the whole path for 0.5 s, looping, and the lamp beside GO lights. GO (the input board's
    right-hand button) plays it. An illegal move flashes its squares red, the CRT names it, no
    lamp. Several pieces out of place: "RESTORE THE BOARD" and the correct position on the CRT.
  - The bot thinks for its time; the digits count down (seconds.hundredths) and the CRT shows
    its search tree as it grows. Its move then lights in red the same way (castling: the
    king's path, then the rook's). Make it on the board; your clock starts when it is made.
  - UNDO (CRT) takes back your last move and the bot's reply: their paths light backwards
    (red for the bot's, green for yours) until the board shows the earlier position.
  - The dial does nothing yet. The Pi 3B+, when online, shows the same screen (scaled).

Running it
  Pi 5:  make play      (stops the show service and the desktop; Esc twice on the CRT or
                         make stop ends it; make start = the show again, make desktop-mode)
  Mac:   make play      (a window; the input board's port: LAB_BOARD_PORT=/dev/cu.usbmodem...)
  Tests: make check_play  (the game's logic, no hardware). LAB_PLAY_SCRIPT and LAB_PLAY_CAPTURE
         drive the program without hands (see play_loop.inc).

Needs
  - Input board firmware protocol 2 (control_board_fw, make release; flash with
    tools/board_flash.sh). Protocol: visual_lab/board_io/PROTOCOL.txt.
  - Chessboard firmware in normal mode (the team's repo with APP_BRINGUP_CONSOLE 0; flashing:
    software/chessboard_play/release/FLASHING.txt; NOT with the Pi's stock openocd).
  - A straight-through RJ45 between the input board's J302 and the chessboard's J400, plus a
    ground wire between the boards unless the power cable already joins their grounds.

Files
  play_game.c    the game: phases, clocks, GO, UNDO, what the LEDs / lamp / digits show
  play_rules.c   reading the board against the position; move paths and their animation
  play_position.c  a set-up position: engine state, FEN for the search worker, can it be played
  chessboard.c   the chessboard through the input board (@CB lines, LED picture), and naming
                 every piece by the piece table (GET_SQUARE, then CALIBRATE)
  piece_tags.c   the fixed piece table: piece_tags.tsv, every tag's UID and the piece it is
                 (made by tools/read_piece_tags.py --start; LAB_PIECE_TAGS names another file)
  play_screen.c  the CRT screen (also drawn by the Pi 3B+)
  play_loop.inc  main.c's loop for --play: the game, the bot's search, the picture
  The bot's search runs in build/live_game_worker --search (one process per bot move), the
  same worker and tree view as the show.
