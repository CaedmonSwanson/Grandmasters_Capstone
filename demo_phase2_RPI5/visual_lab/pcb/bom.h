#ifndef VISUAL_LAB_PCB_BOM_H
#define VISUAL_LAB_PCB_BOM_H
/*
 * bom.h - one board's bill of materials, as tools/build_bom.py wrote it from the team's
 * Altium files (visual_lab/assets/bom/<board>.bom.tsv; the format is in that tool's header
 * and in design/pcb.md 2.6.3). The PCB VIEWER's BOM tab shows it on the main CRT.
 *
 * One BomLine is one kind of part with its quantity and the eight fields the files hold for
 * it (value, comment, footprint, description, maker, part number, supplier and its number).
 * Its BomParts are the places on the board: the designator as printed, the schematic sheet,
 * the side, and the box around its pads in the board asset's millimetres, so the viewer can
 * outline the parts on the copper. A field the files do not hold is an empty string and is
 * never drawn. Pure C, no raylib: tests/pcb_test.c reads all five files with this alone.
 */
#include <stdbool.h>

/* The eight fields of a line, in the file's order. */
enum {
    BOM_VALUE,           /* what the sheet shows beside the part ("10k", "TCA9534APWR") */
    BOM_COMMENT,         /* the PcbDoc's comment, when it differs from the value */
    BOM_FOOTPRINT,
    BOM_DESCRIPTION,
    BOM_MAKER,
    BOM_PART,            /* the maker's part number */
    BOM_SUPPLIER,
    BOM_SUPPLIER_PART,   /* the supplier's own number */
    BOM_FIELDS
};
/* Columns bom_sort orders by. BOM_SORT_PARTS is designator order (C1, C2, C10, R1), the file's. */
enum { BOM_SORT_PARTS, BOM_SORT_QTY, BOM_SORT_VALUE, BOM_SORT_COMMENT, BOM_SORT_FOOTPRINT };

typedef struct {
    int line;                 /* index into Bom.lines */
    int component;            /* index into the board asset's components (PcbBoard.components) */
    char designator[32];      /* as printed on the board ("R210_A3") */
    char sheet[48];           /* the schematic sheet it is drawn on (the SchDoc's name), "" if none */
    bool bottom;              /* on the bottom side */
    float x, y;               /* its origin, board millimetres, centred as pcb_load leaves the board */
    float x0, y0, x1, y1;     /* the box around its pads, the same frame */
} BomPart;

typedef struct {
    int number;               /* as in the file, from 1 */
    int quantity;
    int first;                /* its parts are Bom.parts[first .. first + quantity - 1] */
    bool purchased;           /* the part number comes from the team's purchase list, not the
                                 Altium files (the RFID module only); its text ends in " *" */
    const char *field[BOM_FIELDS];   /* "" when the files hold none */
} BomLine;

typedef struct {
    char board[32];           /* the board id: rfid, chessboard, sensor, power, dac */
    char pcb_source[200];     /* the PcbDoc it was made from, relative to the Altium folder's parent */
    char project[96];         /* that PcbDoc's folder: the Altium project's name */
    int sheets;               /* how many SchDoc sheets were read */
    BomLine *lines; int line_count;
    BomPart *parts; int part_count;
    int has[BOM_FIELDS];      /* how many parts carry each field (the file's HAS records) */
    int purchased;            /* lines whose part number is from the purchase list */
    int *order;               /* line indices in the order shown (bom_sort) */
    int sort; bool descending;
    char *text;               /* the file's text; every string above points into it */
    char error[200];          /* why bom_load failed, in words */
} Bom;

/* Reads a .bom.tsv into an empty (or unloaded) Bom. centre_x, centre_y: the board's origin_x,
 * origin_y (PcbBoard), taken off every coordinate so the parts lie in the frame pcb_load leaves
 * the board in. False, with bom->error in words, when the file is missing or malformed; the Bom
 * is then empty (bom_unload is still safe). */
bool bom_load(Bom *bom, const char *path, float centre_x, float centre_y);
void bom_unload(Bom *bom);
/* Orders bom->order by a column (BOM_SORT_*): text in natural order, quantity by number, ties
 * and BOM_SORT_PARTS by the first designator. descending reverses the column's order. */
void bom_sort(Bom *bom, int column, bool descending);
/* The line's designators within max characters (out holds max + 1): "C301 C302 C303 +11".
 * Equal names are counted once ("R_B x6"). */
void bom_designators(const Bom *bom, const BomLine *line, char *out, int max);

#endif
