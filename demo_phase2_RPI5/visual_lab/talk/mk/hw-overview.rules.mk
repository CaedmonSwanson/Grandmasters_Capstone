# hw-overview.rules.mk - lane hw-overview's own target (CONTRACT.md 4.3), read at the end of the Makefile.
#
#   make check_talk_finale [OUT=DIR]   this Mac only, not in CHECKS (it starts the program four times,
#                        about half a minute): the finale's camera at 0, 4.5 and 9.5 s must be the
#                        scene's three poses (the glass filling the canvas, the CRT's front, the
#                        overview), and its card must put Questions? at y 410 with the four names of
#                        config/talk_text.conf and at y 372 with thanks.members empty (a scratch text
#                        file through LAB_TALK_TEXT). Each run is one --capture picture through
#                        tools/talk_run.py (hidden, its files in OUT/talk_finale); under --capture the
#                        finale's page logs its camera, the poses and the card (page_finale.c).
TALK_FINALE_OUT = $(abspath $(or $(OUT),build/captures))/talk_finale
.PHONY: check_talk_finale
check_talk_finale: all
	@rm -rf "$(TALK_FINALE_OUT)" && mkdir -p "$(TALK_FINALE_OUT)"
	@printf 'thanks.members =\n' > "$(TALK_FINALE_OUT)/no_members.conf"
	@set -e; for case in "0 glass" "4.5 CRT" "9.5 overview"; do \
	    set -- $$case; \
	    $(PYTHON) tools/talk_run.py --out "$(TALK_FINALE_OUT)/t$$1" --seconds 60 -- --talk --talk-fresh --talk-slide finale \
	        --talk-at $$1 --capture "$(TALK_FINALE_OUT)/finale_t$$1.png" > /dev/null; \
	    log="$(TALK_FINALE_OUT)/t$$1/primary.log"; \
	    cam=$$(grep -h "^Finale camera: t $$(printf '%.2f' $$1) " "$$log" | head -1 | sed 's/.*position/position/'); \
	    pose=$$(grep -h "^Finale pose $$2" "$$log" | head -1 | sed 's/.*position/position/'); \
	    if [ -z "$$cam" ] || [ "$$cam" != "$$pose" ]; then echo "check_talk_finale: FAIL at $$1 s: camera '$$cam', pose '$$pose'"; exit 1; fi; \
	    echo "check_talk_finale: at $$1 s the camera is the $$2 pose ($$cam)"; \
	done
	@grep -q 'Questions? at y 410' "$(TALK_FINALE_OUT)/t9.5/primary.log" || { echo "check_talk_finale: FAIL: with the names, Questions? is not at y 410"; exit 1; }
	@$(PYTHON) tools/talk_run.py --out "$(TALK_FINALE_OUT)/no_members" --seconds 60 -e LAB_TALK_TEXT="$(TALK_FINALE_OUT)/no_members.conf" \
	    -- --talk --talk-fresh --talk-slide finale --talk-at 13 --capture "$(TALK_FINALE_OUT)/finale_no_members_t13.png" > /dev/null
	@grep -q 'no names, Questions? at y 372' "$(TALK_FINALE_OUT)/no_members/primary.log" || { echo "check_talk_finale: FAIL: without names, Questions? is not at y 372"; exit 1; }
	@echo "check_talk_finale: OK (three poses; Questions? at y 410 with the names, 372 without); pictures in $(TALK_FINALE_OUT)"
