# // ECE453 CHESS-ENGINE

Custom handcoded chess engines, the core is chess.c where the actual rules are enforced, moves made,
and legal lists of legal moves for bots is generated. Take a look at the chess.c brief for more information
on the internals, primarily uses bit shifting and masking, so it's very fast, ~150-200 nanoseconds for the
key generate_legal_moves(), which is ~250 faster than the public python chess library, so this is a huge
advangtage. It's been very heavily tested, supports castling, en-passant and promotion, all quite tightly coded,
no gaps in logic such as you can castle through a check or something, even code to check that en-passant is legal
because technically there's a situation where the captured pawn reveals a line of attack on the king, etc. 3
repeat positions by one side leads to a automatic draw, 50/75 move limit draws haven't been coded yet but
that's very edge case for now (super long, rare endgames). Chess.c has been coded specifically for bots, so in
the future if there's any search or evaluation algorithms that would either rely on or benifit from some deep
nternal access to the chess engine, we can add that in, develop in cordination with bots.

Search is where all of the real bot work lives. V1 and 2 implemented alpha beta pruning on minimax search trees,
added piece table evaluation functions, then tied in move ordering and some limited quiesce searches. Pretty decent
core, at the moment the best bot is ~2,200 ELO, on par with a human chess master, worse than any IM or GM. The next
big areas for development live in a more generalized iterative deepening algorithm (key for endgames), searching the
Principle Variation line first, and certainly Zobrist hashing transposition tables, with those 3 changes implemented
well I'm quite confident it'll be 2,500+ ELO, true Grandmaster, at the level where only ~1,000 humans in the world
could beat it. For coding your own bots, take a look at the ones at the bottom of search.c, if you implement a new
ordering algo or evaluation function, it's as simple as adding a few lines of code to a function and calling
bot_make_move_base.

Note, AI was used to create the graphics and assist in creating a bot development testing harness so we can run against
stockfish, but all our own bot's search algorithm and the engine itself they are running on, that should remain handcoded.
I'm fine with using AI to help in prototype development, testing and research, but everything that is core to our bots
should remain handcoded. For example I've used AI to catch hard bugs, but it gives me hints to where the issue is then I am
still hand tracing it, finding it, and patching it. Later on I will write my own graphics from scratch for the CRT, but first
I want to get the bots themselves a little further along.

## // Most important public functions for bots

### // chess.c

```text
chess_move_undo_t make_bot_move(chess_state_t *chess_state, chess_move_t move); - DON"T CALL make_move() !!!
void undo_bot_move(chess_state_t *chess_state, chess_move_t move, chess_move_undo_t undo);
void generate_legal_moves(chess_state_t *chess_state, chess_move_list_t *legal_moves);
bool under_attack(chess_state_t *chess_state, uint8_t square, chess_move_t move, bool apply_move);
void get_attack_vectors(chess_state_t *chess_state, chess_attack_vectors_t *attack_vectors, uint8_t square, chess_move_t move, bool apply_move);
```

### // search.c

```text
bool bot_v1_make_move(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int ply_depth);
int alpha_beta_minimax(SearchContext *ctx, chess_state_t *chess_state, int depth, int ply, int alpha, int beta, bool maximizingPlayer, bool quiesce);
```

### // piece_tables.c

```text
void init_piece_tables();
int piece_table_eval(const chess_state_t *state);
```

## // Existing bots

- bot_v1 : basic material evaluation bot, ~800 ELO
- pc_table_base: piece table evaluation, ~1600 ELO
- pc_table_MVV_LVA: same piece table evaluation but with MVV-LVA move ordering, 20 times faster, still ~1600 ELO
- pc_table_MVV_LVA_q: Using MVV-LVA move ordering but with Quiesce search, at 7 plies ~2000-2200 ELO

## // Setup instructions

### // Raylib installation

Raylib is a C library providing windows, drawing, mouse/keyboard input, and related graphics functions.
It becomes part of the compiled application.

For our project, its installation consists of:
Downloading the pinned raylib 5.5 source into vendor/raylib/.
Compiling that source into vendor/raylib/src/libraylib.a.
Compiling our UI with declarations from raylib.h.
Linking our application with libraylib.a.

The Makefile should handle all four. No Homebrew raylib package, Windows raylib installer,
pip package, or global library installation is required.

### // macOS

On macOS, install Apple’s Command Line Tools:

```sh
xcode-select --install
```

Finish the installer, then verify:

```sh
cc --version
make --version
python3 --version
git --version
```

- `make run` — play against the bot
- `make bot_fight` — play your bot against stockfish (up to 3100)

### // Windows

Open PowerShell as administrator:

```powershell
wsl --install -d Ubuntu
```

Restart if prompted. Open Ubuntu from the Start menu and create its username/password.
New installations use WSL2 by default. Microsoft’s installation guide (https://learn.microsoft.com/en-us/windows/wsl/install).

If WSL was already installed, update it:

```powershell
wsl --update
```

Run the following inside Ubuntu, not PowerShell:

```sh
sudo apt update
sudo apt install build-essential git python3 ca-certificates curl \
  libasound2-dev libx11-dev libxrandr-dev libxi-dev \
  libgl1-mesa-dev libglu1-mesa-dev libxcursor-dev \
  libxinerama-dev libwayland-dev libxkbcommon-dev xwayland
```

These supply the compiler and graphics libraries raylib needs. Raylib dependency reference (https://github.com/raysan5/raylib/wiki/Working-on-GNU-Linux).
Clone and run inside Ubuntu:

```sh
cd ~
git clone https://git.doit.wisc.edu/engr/ece/cmpe_courses/students/ece453/f26/team-05/software/chess-engine.git chess-engine
cd chess-engine
```

- `make run` — play against the bot
- `make bot_fight` — play your bot against stockfish (up to 3100)
