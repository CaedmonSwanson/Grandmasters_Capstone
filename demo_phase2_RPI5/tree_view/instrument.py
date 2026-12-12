#!/usr/bin/env python3
"""Build-only hooks around the real search, fail loudly if its structure changes"""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build" / "tree"
OUT.mkdir(parents=True, exist_ok=True)


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise SystemExit(f"Tree instrumentation needs updating near: {old}")
    return text.replace(old, new, 1)


def function(text, name, edit):
    match = re.search(rf"^(?:static )?(?:int|bool) {name}\([^{{]*\)\s*{{", text, re.M)
    if not match:
        raise SystemExit(f"Tree instrumentation cannot find {name}")
    start = match.start()
    # Match C braces while skipping comments and strings
    tokens = re.finditer(r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|[{}]', text[match.end()-1:])
    nesting = 0
    for token in tokens:
        if token.group() == "{":
            nesting += 1
        elif token.group() == "}":
            nesting -= 1
            if nesting == 0:
                end = match.end()-1+token.end()
                return text[:start] + edit(text[start:end]) + text[end:]
    raise SystemExit(f"Unclosed function {name}")


source = (ROOT / "search.c").read_text()
for name in ("alpha_beta_minimax", "alpha_beta_minimax_TT", "alpha_beta_minimax_TT_V2"):
    def wrap(body, name=name):
        header, contents = body.split("{", 1)
        params = re.search(r"\(([\s\S]*)\)", header).group(1)
        args = [re.findall(r"\w+", p)[-1] for p in params.split(",")]
        impl = header.replace(name+"(", name+"_traced_body(")
        contents = replace_once(contents, "    // If white", "    tree_trace_children(chess_state, &legal_moves);\n    // If white")
        contents = contents.replace("ctx->tt_hits++;", "ctx->tt_hits++;\n            tree_trace_flag(TREE_TT);")
        wrapper = "__attribute__((no_instrument_function)) " + header + "{\n"
        wrapper += "    uint32_t trace_token = tree_trace_enter(chess_state, depth, ply);\n"
        wrapper += f"    int trace_score = {name}_traced_body({', '.join(args)});\n"
        wrapper += "    tree_trace_leave(ctx, trace_token, trace_score, alpha, beta);\n"
        wrapper += "    return trace_score;\n}\n"
        return "static " + impl + ";\n" + wrapper + "\nstatic " + impl + "{" + contents
    source = function(source, name, wrap)

# (Wrappers skip -finstrument-functions: the bodies keep the worker's parent-death check.)
# Quiescence: the same wrapper (a leaf's own call is that leaf, every deeper call
# a child), and its candidate moves recorded after its filter and ordering.
for name in ("Quiesce", "Delta_Quiesce", "SEE_Quiesce"):
    def qwrap(body, name=name):
        header, contents = body.split("{", 1)
        params = re.search(r"\(([\s\S]*)\)", header).group(1)
        args = [re.findall(r"\w+", p)[-1] for p in params.split(",")]
        impl = header.replace(name+"(", name+"_traced_body(")
        ordered = "        ctx->order(chess_state, legal_moves);\n    }\n"
        contents = "\n    tree_trace_flag(TREE_Q);" + replace_once(contents, ordered, ordered + "    tree_trace_qchildren(chess_state, legal_moves);\n")
        wrapper = "__attribute__((no_instrument_function)) " + header + "{\n"
        wrapper += "    uint32_t trace_token = tree_trace_qenter(chess_state, ply);\n"
        wrapper += f"    int trace_score = {name}_traced_body({', '.join(args)});\n"
        wrapper += "    tree_trace_qleave(ctx, trace_token, trace_score, alpha, beta);\n"
        wrapper += "    return trace_score;\n}\n"
        return "static " + impl + ";\n" + wrapper + "\nstatic " + impl + "{" + contents
    source = function(source, name, qwrap)

for name, depth in (("bot_make_move_base", "ply_depth"), ("bot_make_move_TT", "ply_depth"), ("bot_make_move_TT_ID_PV", "ply_depth_i")):
    def root(body, depth=depth):
        before = "for(int move_i = 0; move_i < legal_moves.count; move_i++){"
        body = replace_once(body, before, f"tree_trace_iteration(ctx, chess_state, &legal_moves, {depth});\n        " + before)
        if depth == "ply_depth_i":
            before = "ctx->completed_iteration_depth = ply_depth_i;"
            body = replace_once(body, before, before + "\n        tree_trace_complete(ctx, iteration_best_score, &iteration_line);")
        return body
    source = function(source, name, root)

# Only calls in the search copy are redirected, chess.c remains untouched
source = source.replace("make_bot_move(", "tree_trace_move(")
source = '#include "tree_view/trace.h"\n#line 1 "search.c"\n' + source
(OUT / "search.c").write_text(source)

worker = (ROOT / "bot_worker.c").read_text()
before = "bool found = bot != NULL && bot->choose(ctx, &state, &move, shared->depth);"
worker = replace_once(worker, before, "tree_trace_begin(ctx, &state, shared->depth);\n        " + before + "\n        tree_trace_end(ctx, move, found);")
(OUT / "worker.c").write_text('#include "tree_view/trace.h"\n' + worker)
