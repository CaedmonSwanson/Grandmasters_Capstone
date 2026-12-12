/*
 * pcb_test.c - make check_pcb: the PCB viewer's bill of materials, without a window
 * (design/pcb.md test T1, the BOM half).
 *
 * Loads the five tables tools/build_bom.py made from the team's Altium files through
 * visual_lab/pcb/bom.c, the reader the viewer uses, and checks that they add up: the quantities
 * of each board's lines sum to the parts on that board (159, 112, 153, 36, 63), every part sits
 * in its own line, sorting by each column keeps its order, a line's designators fit any width,
 * the RFID module's part numbers marked " *" all come from the team's purchase list, and a
 * missing or broken file is refused in words. Run from demo_phase2_RPI5 (make does).
 */
#include "visual_lab/pcb/bom.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

#define CHECK(condition, ...) do { \
    checks++; \
    if (!(condition)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } \
} while (0)

static const char *boards[] = { "rfid", "chessboard", "sensor", "power", "dac" };
static const int parts_on_board[] = { 159, 112, 153, 36, 63 };

/* Is this part number one of the purchase list's rows (rfid_purchase.tsv, first column)? */
static bool in_purchase_list(const char *part)
{
    FILE *f = fopen("visual_lab/assets/bom/rfid_purchase.tsv", "r");
    if (!f) return false;
    char line[1024];
    bool found = false;
    size_t n = strlen(part) - 2;                     /* without the " *" */
    while (!found && fgets(line, sizeof(line), f))
        found = !strncmp(line, part, n) && line[n] == '\t' && strncmp(line, "SOURCE\t", 7);
    fclose(f);
    return found;
}

static void check_board(int b)
{
    char path[128];
    snprintf(path, sizeof(path), "visual_lab/assets/bom/%s.bom.tsv", boards[b]);
    Bom bom;
    bool ok = bom_load(&bom, path, 50, 50);
    CHECK(ok, "%s loads (%s)", path, bom.error);
    if (!ok) return;
    CHECK(!strcmp(bom.board, boards[b]), "%s: board id %s", path, bom.board);
    CHECK(bom.part_count == parts_on_board[b], "%s: %d parts, expected %d", path, bom.part_count, parts_on_board[b]);
    CHECK(bom.pcb_source[0] && bom.project[0] && bom.sheets > 0, "%s: names its PcbDoc, project and sheets", path);

    /* Every part in its own line, the lines' parts one after another, quantities adding up. */
    int sum = 0;
    for (int l = 0; l < bom.line_count; l++) {
        const BomLine *line = &bom.lines[l];
        sum += line->quantity;
        CHECK(line->quantity > 0 && line->first >= 0 && line->first + line->quantity <= bom.part_count,
              "%s: line %d holds parts %d..%d", path, line->number, line->first, line->first + line->quantity - 1);
        for (int p = line->first; p < line->first + line->quantity && p < bom.part_count; p++)
            CHECK(bom.parts[p].line == l, "%s: part %s in line %d", path, bom.parts[p].designator, line->number);
        for (int k = 0; k < BOM_FIELDS; k++) CHECK(line->field[k] != NULL, "%s: line %d field %d", path, line->number, k);
    }
    CHECK(sum == bom.part_count, "%s: quantities add up to %d, parts %d", path, sum, bom.part_count);
    for (int p = 0; p < bom.part_count; p++) {
        const BomPart *part = &bom.parts[p];
        CHECK(part->designator[0] && part->component >= 0 && part->x0 <= part->x1 && part->y0 <= part->y1,
              "%s: part %d (%s) has a designator, a component and a box", path, p, part->designator);
    }
    for (int k = 0; k < BOM_FIELDS; k++) {
        int carry = 0;
        for (int p = 0; p < bom.part_count; p++) carry += bom.lines[bom.parts[p].line].field[k][0] != 0;
        CHECK(carry == bom.has[k], "%s: HAS field %d says %d, the lines %d", path, k, bom.has[k], carry);
    }

    /* The purchase list: only the RFID module, and every mark is a row of the list. */
    int marked = 0;
    for (int l = 0; l < bom.line_count; l++) {
        if (!bom.lines[l].purchased) continue;
        marked++;
        CHECK(in_purchase_list(bom.lines[l].field[BOM_PART]), "%s: %s is in rfid_purchase.tsv", path, bom.lines[l].field[BOM_PART]);
    }
    CHECK(marked == bom.purchased, "%s: %d marked lines, counted %d", path, marked, bom.purchased);
    CHECK(b == 0 ? bom.purchased > 0 : bom.purchased == 0, "%s: purchase-list part numbers on the RFID module only", path);

    /* Centring: the same file at another centre moves every part by the difference. */
    Bom moved;
    if (bom_load(&moved, path, 40, 70)) {
        CHECK(moved.parts[0].x == bom.parts[0].x + 10 && moved.parts[0].y == bom.parts[0].y - 20,
              "%s: the centre is taken off every coordinate", path);
        bom_unload(&moved);
    }

    /* Sorting: each column, both ways; the order stays a permutation. */
    for (int column = BOM_SORT_PARTS; column <= BOM_SORT_FOOTPRINT; column++) {
        for (int down = 0; down < 2; down++) {
            bom_sort(&bom, column, down);
            int seen[256] = { 0 };
            bool permutation = bom.line_count <= 256;
            for (int i = 0; permutation && i < bom.line_count; i++) permutation = !seen[bom.order[i]]++;
            CHECK(permutation, "%s: sort %d keeps every line once", path, column);
            if (column == BOM_SORT_QTY)
                for (int i = 1; i < bom.line_count; i++) {
                    int a = bom.lines[bom.order[i - 1]].quantity, c = bom.lines[bom.order[i]].quantity;
                    CHECK(down ? a >= c : a <= c, "%s: quantity order at row %d", path, i);
                }
        }
    }
    bom_sort(&bom, BOM_SORT_PARTS, false);
    for (int i = 0; i < bom.line_count; i++) CHECK(bom.order[i] == i, "%s: designator order is the file's", path);

    /* The designators of every line fit every width from 0 to 40 characters. */
    for (int l = 0; l < bom.line_count; l++)
        for (int width = 0; width <= 40; width++) {
            char text[64];
            bom_designators(&bom, &bom.lines[l], text, width);
            CHECK((int)strlen(text) <= width, "%s: line %d at width %d gave \"%s\"", path, bom.lines[l].number, width, text);
        }
    bom_unload(&bom);
}

int main(void)
{
    for (int b = 0; b < 5; b++) check_board(b);

    /* The words of the designator list: all of them when they fit, "+N" for the rest, x6 for repeats. */
    Bom sensor;
    if (bom_load(&sensor, "visual_lab/assets/bom/sensor.bom.tsv", 0, 0)) {
        const BomLine *big = &sensor.lines[0];
        for (int l = 0; l < sensor.line_count; l++) if (sensor.lines[l].quantity > big->quantity) big = &sensor.lines[l];
        char text[64];
        bom_designators(&sensor, big, text, 21);
        CHECK(strstr(text, " +") != NULL, "the largest line says how many more: \"%s\"", text);
        printf("sensor, the largest line: %d x %s, \"%s\"\n", big->quantity, big->field[BOM_VALUE], text);
        bom_unload(&sensor);
    }
    Bom dac;
    if (bom_load(&dac, "visual_lab/assets/bom/dac.bom.tsv", 0, 0)) {
        bool repeated = false;
        for (int l = 0; l < dac.line_count && !repeated; l++) {
            char text[256];
            bom_designators(&dac, &dac.lines[l], text, 200);
            repeated = strstr(text, " x") != NULL;
            if (repeated) printf("dac, a repeated designator: \"%s\"\n", text);
        }
        CHECK(repeated, "the VGA adapter's repeated designators are counted (R_R x6)");
        bom_unload(&dac);
    }

    /* A missing file and a broken one are refused in words, and leave the Bom empty. */
    Bom none;
    CHECK(!bom_load(&none, "visual_lab/assets/bom/none.bom.tsv", 0, 0) && strstr(none.error, "none.bom.tsv")
          && !none.lines && !none.text, "a missing file: \"%s\"", none.error);
    const char *bad_path = "build/pcb_test_bad.bom.tsv";
    FILE *f = fopen(bad_path, "w");
    if (f) {
        fputs("BOMVIZ\t1\nBOARD\tx\nCOUNT\t2\t1\nLINE\t1\t1\tv\tc\tf\td\tm\tp\ts\tsp\nPART\t1\t0\tR1\tT\t1\t2\t0\t0\t3\t3\ts\n", f);
        fclose(f);
        Bom bad;
        CHECK(!bom_load(&bad, bad_path, 0, 0) && strstr(bad.error, "Malformed"), "counts that do not add up: \"%s\"", bad.error);
        remove(bad_path);
    }

    printf("%s: %d checks, %d failed\n", failures ? "PCB TEST FAILED" : "PCB test passed", checks, failures);
    return failures != 0;
}
