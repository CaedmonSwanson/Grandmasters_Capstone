# plat-deploy.rules.mk - lane plat-deploy's target (CONTRACT.md 4.3), read at the end of the Makefile.
#
#   make check_deploy   tools/deploy.sh parsed (bash -n), then tests/deploy_copy_test.sh: the deploy
#                       between folders of this Mac standing in for the Pis. The user's settings
#                       files untouched (by checksum), an edit with an old date rebuilt, a renamed
#                       page's old file deleted and nothing else, talk_session*/ and
#                       config/engine_*.txt never sent, both Pis together and nothing restarted
#                       when one failed; the jobs of "run" and "record" run with stand-ins, watched
#                       and fetched; every dry run without contacting a host. Its files: build/deploy_test.
.PHONY: check_deploy
check_deploy:
	bash -n tools/deploy.sh
	bash tests/deploy_copy_test.sh
