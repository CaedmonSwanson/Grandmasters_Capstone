THE SOURCE VIEWER'S CONTENT (the SOURCE CODE window, visual_lab/tree3d/code_view.c; design code.md 2.3-2.5)

plan.tsv (hand-written): the source trees (T), the folders in the explorer's order (D) and the rules that put
  every file of every tree in a folder or leave it out (R; the first matching line wins). Format: its header.
summaries.tsv (hand-written): every word the viewer shows that is not code: the old show's scenes (S), the folder
  texts (D) and written summaries of single files (W). A file without a W line shows its own header comment.
manifest.tsv (GENERATED, version 2): what the program reads. TAB-separated:
  V 2 <date> <files> <lines>
  T <tree> <label> <branch or -> <commit or -> <commit date or -> <1: local changes, else 0>
  S <scene> <title> <file id>
  D <folder id; . is the home page> <label> <text>
  F <file id> <mark: ours|hand|team|lib> <source, from demo_phase2_RPI5> <tree:path in that tree> <lines> <kind> <text>
  kind: w a written summary, h the file's own header comment, s the header comment of the .h beside it.
SOURCES.lock (GENERATED): the commit of every outside tree and the SHA-256 of every copy.
chessboard_fw/, control_board_fw/, pi3b/ (GENERATED copies): the files of the trees that are not in this project
  folder, so the Pis can show them. Never edit them: edit the tree and run the tool.
WORDS_PENDING: while it exists a file with no words is a warning, not a failure.

Refresh everything after adding, moving or deleting a file: make software_view (python3 tools/software_view.py).
Check only: make check_software_view (--check; on a Pi, without the trees, it checks the copies against the lock).
