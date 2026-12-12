PCB EXPLORER

Run from chess_engine:
    make pcb

Source-backed copper, drill and silkscreen geometry from the five imported
Altium boards. The renderer uses meshes in millimetres; no board screenshots
or image billboards are used. All-layer overlay is deliberately translucent.

Controls
    Left drag          Pan
    Control+left drag  Orbit in 3D (Command also works on macOS)
    Mouse wheel        Zoom about the pointer
    1, 2, 3, 4         Isolate that copper layer
    Shift+layer click  Add/remove a layer from the overlay
    0                  All copper layers
    F                  Fit the current view
    R                  Reset to the top view
    E                  Explode/collapse the copper stack
    P / S / D / G      Pours / silk labels / drill holes / grid
    Click copper       Highlight its electrical net
    Tab                PCB/schematic view
    [ / ]              Previous/next schematic sheet
    ?                  Help
    Escape             Close

Preset buttons TOP, 3D and EXPLODE fit the projected board bounds. Exploded
spacing is an inspection aid; the status panel gives the actual stack
thickness stored in the source. Native component STEP bodies are not loaded
in this copper-inspection V1. Square/slot/round drills, capsule/roundrect pads,
mirrored visible silk labels and polygon-clearance holes are supported.

Capture examples
    make pcb ARGS="--board rfid --capture /tmp/pcb.png --frames 4"
    make pcb ARGS="--board rfid --all --orbit -25,50 --explode 8 --capture /tmp/pcb3d.png --frames 4"
    make pcb ARGS="--board dac --schematic --capture /tmp/dac-sch.png --frames 4"

The complete UI renders at native 1600x1200, while the window automatically
fits the monitor work area at approximately 1064x798 on this laptop. The PCB
UI keeps its 1200x900 logical proportions. Board geometry is rendered directly
at the corresponding native pixel resolution. Presentation and input both use
one transform derived from actual GLFW content and framebuffer dimensions.

--capture exports the native 1600x1200 canvas. --window-capture exports the
actual default window backbuffer BEFORE swap, so it also checks the final
presentation transform (it is not another offscreen-canvas screenshot).
--calibrate overlays the native cursor crosshair, mapped UI cursor ring, and
the content/framebuffer/canvas dimensions. With either capture argument alone
the app captures after four frames and closes; --seconds N gives a bounded run.
Board IDs: rfid, chessboard, sensor, power, dac. --layer all or --layer 1..4,
--zoom FACTOR, --no-pours and --no-labels are useful review arguments.

Modules
    pcb.h / data.c     Reusable imported board model and .pcbviz reader
    render.c           Reusable mesh generation, scene rendering and picking; the
                       camera gestures any viewer of a board shares (pcb_view_fit,
                       _orbit, _pan, _zoom, _same: the second display's explorer and
                       the main CRT's PCB VIEWER)
    bom.h / bom.c      A board's bill of materials (assets/bom/<board>.bom.tsv), no
                       raylib: load, sort, a line's designators in a width
    main.c             Desktop controls and application presentation
    tests/check_pick.c Camera/picking regression, without opening a window

The PCB VIEWER's data (demo_phase2_RPI5, design/pcb.md 2.5 and 2.6)
    make pcb_assets         tools/build_bom.py and tools/build_schematics.py read the team's
                            Altium files (software/altium_files, or $LAB_ALTIUM_DIR) with the
                            Python standard library (tools/altium.py) and write assets/bom/ and
                            assets/schematics/ again; the RFID module's empty part numbers come
                            from the team's purchase list when its workbook is reachable (" *")
    make check_pcb_assets   changes nothing: the files are well formed and, where the Altium
                            folder is reachable, the same bytes the tools make now
    make check_pcb          the five BOM files through bom.c (tests/pcb_test.c)
    tools/build_bom.py --links   the datasheet links the symbols hold, printed only

Shared presentation and mouse coordinate mapping live in ../display.c.
Run make visual_check_display for Retina, letterboxing, resized content and
top-menu hit-coordinate regressions without opening a window.

Changing render modes does not require reimporting source files. The native
source extraction and its documented format/validation live in ../import.
