# The Grandmasters Capstone

An RFID chessboard with a hand-coded chess engine and two Raspberry Pis that drive CRT displays. The presentation shows how the engine searches, how the board reads pieces, and how the input and VGA hardware work. The project was built for ECE 453 at UW–Madison by Andrew Miner, Jacob Morris, Miles Sierra, and Caedmon Swanson.

## Hand-coded chess engine

Caedmon Swanson wrote the engine in C. It chooses the computer's moves in games on the RFID board, and its search data drives the presentation's 3D tree.

- Board state, chess rules, and legal move generation. [`chess.c`](demo_phase2_RPI5/chess.c)
- Move selection with minimax, alpha-beta pruning, and iterative deepening. [`search.c`](demo_phase2_RPI5/search.c)
- Piece values and positional weights used to evaluate the board. [`piece_tables.c`](demo_phase2_RPI5/piece_tables.c)

## Browse the project

| Folder | What it does |
| --- | --- |
| [Raspberry Pi 5](demo_phase2_RPI5/README.md) | Runs the engine and the presentation, renders the main CRT, and sends state to the second display. |
| [Raspberry Pi 3B+](demo_phase2_RPI3B/README.md) | Renders companion graphics, instruments, and the chessboard on the second CRT. |
| [Input board firmware](control_board_fw/README.md) | Reads the dial and buttons, drives the lamps and digits, and relays messages between the host and the chessboard. |
| [Chessboard control firmware](chessboard_play/README.md) | Scans the RFID squares, detects moves, and drives the square LEDs. |
| [Altium projects](hardware/README.md) | Schematics, PCB layouts, BOMs, and output jobs for the five boards. |
| [Presentation media](presentation-media/README.md) | The COLOR slide video and installation steps for the RFID field animation. |

## Run the presentation on both Pis

1. On each Pi, start with 64-bit Raspberry Pi OS Bookworm and clone the repository.

   ```sh
   git clone https://github.com/CaedmonSwanson/Grandmasters_Capstone.git
   cd Grandmasters_Capstone
   ```

2. Install the build and video dependencies on each Pi. Install `stockfish` on the Pi 5 if you also want to run the earlier live engine-vs-Stockfish show.

   ```sh
   sudo apt update
   sudo apt install build-essential python3 git ffmpeg libgl1-mesa-dev libegl-dev \
     libx11-dev libxrandr-dev libxi-dev libxcursor-dev libxinerama-dev \
     libasound2-dev libdrm-dev libgbm-dev
   ```

3. On the Pi 5, install the [RFID field file](presentation-media/README.md#rfid-field). The recorded opening search and COLOR slide video are already in the clone.
4. Connect the Pi Ethernet ports directly. Give the Pi 5 `10.45.3.5/24` and the Pi 3B+ `10.45.3.3/24` on that connection. If the addresses change, update `allow` in the Pi 5's `config/link.conf` and `master` in the Pi 3B+'s. The display link uses TCP port 45353.
5. For a desktop preview, build and run from each Pi's project folder. Use `--talk` on the Pi 5 and start the secondary before or after it.

   ```sh
   # Pi 5
   cd demo_phase2_RPI5
   make -j4
   ./build/phase2_primary --talk
   ```

   ```sh
   # Pi 3B+
   cd demo_phase2_RPI3B
   make -j4
   ./build/phase2_secondary
   ```

For the original CRT setup, use the DPI timing and output settings in each Pi project’s `platform/display.ini`. See the per-Pi READMEs for the DRM launcher. On the Pi 5, `Space` advances, `T` toggles the companion view, and `H` opens the presentation controls.

## Build the hardware

Open the [Altium projects](hardware/README.md) on a machine with Altium Designer. Both firmware directories include the project configuration for ModusToolbox. Build and program each for its matching board. The [board link protocol](chessboard_play/docs/packet.md) documents the connections between them.

## License

The team's original software, Altium designs, and presentation media use the [MIT License](LICENSE). See the [third-party notices](THIRD_PARTY_NOTICES.md) for bundled dependencies and assets.
