ECE453 / DUAL DISPLAY PRESENTATION

Run from software/ or chess_engine: make 3d_tree
Primary 1600 x 1200 right; secondary 1024 x 768 left, initially in front.
Both currently target 60 fps; physical CRT targets remain 70/60 Hz. Windows fit
available desktop space and share the GLFW rendering/input coordinate transform.

LIVE GAME (default)
Each launch starts a new game: pc_tb_killer_TT_ID_PV_SEE as White against
Stockfish with UCI_Elo=2000. A loop presents one White/Black move pair. Only
natural loop completion requests the next turn; after game end, it starts a
fresh game. Finished turns are immutable when seeking backward/forward or
resetting. Seeking past an unfinished search requests its latest completed
result after the startup gate; it does not start another search. Pausing the
presentation does not pause the separate engine worker.

The engine budget is 40,000 ms with maximum depth 10. Playback starts when
depth 6 is ready, or the configured maximum if lower; a search/terminal position
that ends sooner can use its last completed depth. Deeper iterations are
opportunistic: when the current tree ends, use the next depth only if ready.
Otherwise finish at the admitted completed depth, without another depth wait.
A seek past search requests the latest completed result instead. Stockfish then
receives 500 ms for its actual reply; the completed board waits for that reply.
A parent watchdog allows ten additional wall seconds, then discards unfinished
work and uses the last completed result. Overrides:
    --search-ms 1..40000
    --search-depth 1..10
    --stockfish PATH       (or LAB_STOCKFISH)
Elo 2000 is the UCI strength setting, not a measured rating of this setup.

Completed iterations publish legal PV boards/SAN and full SearchContext/TT
counters. Geometry is bounded to 880,000 records per iteration; engine counters
are not scaled down. The prior PV root and first searched root receive 4x the
previous per-root/per-ply recording budget; other roots retain their baseline
quotas. Actual added branches depend on the real search. Retained candidates without execution records are distinct
from searched, pruned and TT nodes. A background loader validates immutable
traces and fingerprints. Startup and opponent-response waits have a visible
loading status. Seeking within the tree uses currently available geometry.
Logs and cached iterations remain in the printed /tmp/ece453-live-* directory.

TIMELINE
The default depth-6 tree has 12 seconds of ordinary exploration, two seconds
per depth. Ready deeper iterations can extend it to depth 10 / 20 seconds;
lower configured limits or a search/terminal position ending sooner can shorten
it. A changed preferred line inserts travel back to the common ancestor, then
down the new line, at half a second per actual ply with no stops at intermediate
nodes. BACKTRACK / NEW PV label these legs; the secondary board follows them.
For example, 5 -> 3 -> 5 adds two seconds. The new completed-depth counters
appear at the start of that transfer. Their internal clock retains four virtual
units per iteration, advancing twice as fast during ordinary exploration and
remaining frozen during transfers; these units are not wall-clock seconds.
Available later completed iterations supply distant geometry. No unfinished
search or additional chess depth is fabricated. Live depth spacing compresses
continuously as the camera advances. The view pans with the current PV while
facing straight forward, with a 2.1-ply Z trail and gradual ancestor-based XY
zoom. Eye and target are equally elevated, placing the gold line below center;
automatic branch changes do not rotate the view sideways. Outgoing
geometry stays visible for one traveled ply, then fades over the next; reverse
seeks reproduce the same view. Persistent context keeps each path's first
recorded score/status colors; these are historical, not current-depth verdicts.
All retained prune endpoints have red GPU dots, including context and fading
iterations. TT markers and move labels retain local visibility budgets.
Recorded spacing is unchanged. See TREE_GEOMETRY.txt for layout, camera
formulas and display limits.

After the flight the tree phase goes on (TREE_GEOMETRY.txt, SHOW SEGMENTS): 11.5 s on the
final position the flight reached with the engine's evaluation (its 10 s animation, then
1.5 s on the finished score), then a replay of iterative deepening, 2 s for every completed
depth, in a near top-down view. tree.show_flyby = 1 puts the original 15 s fly-by of the whole
tree from the side between them (config/quality.conf: 0). The search ends with the flight;
tree.show_segments = 0 brings back the flight alone. Let T be the tree duration, including
branch transfers and the segments (the depth-6 seed: 12 + 11.5 + 12 = 35.5 s, depth 10:
20 + 11.5 + 20 = 51.5 s, plus transfers; 15 s more each with the fly-by):
        0-T       Live search and synchronized PV chessboard
        T-T+64    RFID field, central slice and instruments
     T+64-T+66    Mystery piece flickers into identified piece
     T+66-T+69    Sixteen native PCB modules fade in
     T+69-T+84    Four parallel chains, 16 scan batches over 15 seconds
     T+84-T+87    Completed position, move highlight and chess-surface fade
    T+87-T+209    Connected system, DAC raster and CRT entry
Base duration: 244.5 seconds at depth 6 or 260.5 at depth 10 (259.5 / 275.5 with the
fly-by, 221 / 229 with tree.show_segments = 0), plus branch transfers.
Startup and the opponent response can add wall-clock waiting. The timeline
can grow while search is open; after finishing the turn, later geometry cannot
reopen or extend it. The scan's final position follows the real Stockfish reply;
if White ends the game without a reply, detection uses White's final move.
RFID timing, UIDs, circuit waveforms and proposed transport remain modeled.

--recorded selects the saved 224-second endgame fixture instead:
    tree 0-15 / RFID 15-79 / board 79-102 / system 102-224
It retains the depth-8 Kf5 line and two-second iteration buildup. --trace FILE
also selects recorded mode. make visual_search regenerates the trace/sidecar.

CONTROLS
TREE/RFID/BOARD/LINKS open phases. Space pauses/resumes; Tab advances;
Left/Right scrub; R resets this turn; Escape closes. Clicking between windows
keeps playback running. The timeline stays available through CRT entry.
Left-drag orbits; Shift+left-drag pans; wheel zooms. These gestures pause.
Panning moves the orbit pivot. Resume restores automatic layers and eases
camera offsets back to the presentation path over three seconds.
In the tree the wheel zooms toward the lines under the pointer, out until the
whole loaded tree fits and in close; W A S D pan, Q/E (-/+, PageDown/PageUp)
zoom, Shift is faster, F frames the whole tree, Home or B glides back to the
animation's camera (TREE_GEOMETRY.txt, FREE CAMERA).
Click a PCB surface to pause and seek both displays to its animation. Antenna
modules seek the RFID close-up. E/0 or ALL shows all copper; 1-4 isolates.
Absent layers have a faint outline. Exploded spacing is an inspection aid.
C/F toggles RFID cloud/lines; there is no 3D section plane.
Search tree (inspector): hovering a line or node shows a tooltip (move, path,
ply, depths, score, status, bound, children). A click without a drag selects
it: the show pauses, its path from the root is drawn bright and the secondary
shows its position, the move that led there and why it was searched, pruned or
taken from the table; a final position shows the static evaluation. Esc or a
click on empty space clears; resuming clears too. See TREE_GEOMETRY.txt.

PCB VIEWER pauses and opens the relevant native board inside the secondary.
Left-drag orbits; Shift-drag pans; wheel zooms; E/0 shows ALL; 1-4 isolates;
X explodes; F/R fits/resets; P/S/D/G toggles pours/silk/drills/grid. Click copper
picks a net. Tab switches PCB/schematic; [ and ] changes sheets. RETURN closes
inspection but stays paused. RESUME/Space closes it and resumes. Resume or an
explicit seek from the primary closes it too; ordinary pause/resume preserves
the displayed scene and scope source. Standalone make pcb uses E to explode.

MODEL AND HARDWARE NOTES
../README.md has the current RFID/system schedules, controls and provenance.
RFID_MODEL.txt / PHYSICS_NOTES.txt describe the coupled-loop approximation;
field color is spatial |grad |B|| in T/mm, not a time derivative. LOAD DELTA
crossfades to the modeled load-induced difference and back. Lines/arrows show
total B. The close-up is a selected Type 2 READ of illustrative memory bytes.
The full array uses four parallel modeled NFC-A inventory chains. Recorded
transactions can replace that fixture through LAB_ACQUISITION_REPLAY; see
../assets/acquisition_replay.txt. Real chess does not imply live RFID hardware.

circuit_sources.txt records native parts/nets, analytical assumptions and the
exported power feedback-divider discrepancy. VGA_NOTES.txt describes the
189 MHz, 1600 x 1200 @ 70 Hz target, native resistor weights and 75-ohm load.
No HSPICE run, bench calibration or 189 MHz software loop is claimed.
Native copper, vias, pours and schematic vectors come from Altium sources.
Assembly placement/routing remain integration scenarios. The downloaded CRT
is a licensed generic stand-in, not exact KDS1911 CAD. Its screen uses a frozen
render of this turn's search before the next game position begins.

CAPTURE AND CHECKS
Arguments for make 3d_tree ARGS="...":
    --once
    --at 7 --frames 4 --capture /tmp/live-tree.png
    --recorded --at 27 --frames 4 --capture /tmp/underside.png
    --recorded --at 91.5 --frames 6 --capture /tmp/scan.png
    --recorded --at 175 --frames 6 --capture /tmp/red.png --secondary-capture /tmp/scope.png
    --recorded --at 218 --frames 4 --capture /tmp/crt.png

--at pauses; --start plays. Live boundaries vary with branch travel; use the
labeled timeline. Fixed-time hardware examples explicitly select --recorded.
Live captures wait through startup and any required opponent reply; tree seeks
clamp to available data. --capture saves the native canvas;
--window-capture saves the actual framebuffer. --frames/--seconds close the run;
--single disables the companion. --pcb-viewer BOARD opens secondary inspection;
--layer 0..4 overrides copper. LAB_CAPTURE_DIR selects milestone still captures.
--once logs phase/process timing, CPU fraction of one core and peak RSS.
Capture export affects profiling; laptop timings are not Pi benchmarks.

Headless checks from chess_engine:
    ./build/tree3d --validate
    make visual_check_live_tree visual_check_live_view visual_check_live_context
    make visual_check_live_game
    make visual_check_context visual_check_presentation visual_check_acquisition
    make visual_check_rfid visual_check_physics visual_check_diagnostics
    make visual_check_field_math visual_check_camera visual_check_camera_control
    make visual_check_system visual_check_vga visual_check_circuit
    make visual_check_display visual_check_pick visual_check_navigation
Numerical checks cover declared models, actual game/PV state, immutable imports,
timeline caps, late-upload stability, input rejection, legal move pairs and
watchdog recovery.
Native/window image review is separate from these checks.

MODULES
main.c: timeline/UI/capture; presentation.h: versioned display snapshot.
local_link.c: local mapped-file display transport and command mailbox.
live_view.c: worker lifetime, background trace validation and turn cache.
../live/worker.c: real bot/Stockfish game and completed-iteration publication.
search_context.c: legal live/recorded boards and measured search counters.
tree_geometry.inc: nested territories, iteration geometry and actual PV routes.
acquisition_model.c: typed NFC inventory fixture and TSV replay pipeline.
rfid*.c: field/circuit/protocol; full_board.c: native array and ghost pieces.
secondary_board.c: existing 2D board style, bot labels and search/TT statistics.
eval_view.c: the engine's static evaluation of one position, animated (EVAL_VIEW.txt).
secondary_system.c/circuit_model.c: analytical circuit instruments.
system_scene.c: orthogonal cables, PCB picking and board tour.
vga_signal.c: pixel codes, resistor DAC and raster/scope timing.
The renderer does not link the engine. Handwritten algorithms remain unchanged.
Live UART/Ethernet, Pi deployment and hardware calibration remain future work.
