# tests/mwc-src.sh - sets MWC_SRC, mwc's sources for the container. Sourced from mwt's
# root by the host side of what runs in one (container.sh, oldwayland.sh, fonts.sh,
# redraw.sh, gles.sh, terms.sh).
#
# They are those of one commit of mwc, which tests/mwc.commit names. They are taken out
# of the repository in MWC_DIR (../mwc, beside mwt), whatever is checked out or changed
# there. mwc changes, and its vinput, and mwc itself for evil_mwc, were tested here with
# that commit. The CI checks out the same one (.github/workflows/check.yml). Run make
# evil, make oldwayland and make fonts for a new commit in tests/mwc.commit.
#
# MWC_COMMIT names another commit. MWC_COMMIT=worktree takes MWC_DIR as it is, to test
# mwt with changes in mwc.
MWC_DIR=$(readlink -f "${MWC_DIR:-../mwc}")
MWC_COMMIT=${MWC_COMMIT:-$(cat tests/mwc.commit)}
MWC_TMP=
if [ "$MWC_COMMIT" = worktree ]; then
	MWC_SRC=$MWC_DIR
else
	MWC_TMP=$(mktemp -d /tmp/mwt-mwc.XXXXXX) || exit 1
	trap 'rm -rf "$MWC_TMP"' EXIT
	MWC_SRC=$MWC_TMP
	git -C "$MWC_DIR" cat-file -e "$MWC_COMMIT^{commit}" 2>/dev/null || {
		echo "mwc's commit $MWC_COMMIT is not in the repository $MWC_DIR (MWC_DIR): fetch it there, or MWC_COMMIT=worktree"
		exit 1
	}
	# All of it or nothing. A tree that was cut short would be built as it is.
	(set -o pipefail; git -C "$MWC_DIR" archive "$MWC_COMMIT" | tar -x -C "$MWC_SRC") || {
		echo "mwc's commit $MWC_COMMIT could not be taken out of $MWC_DIR"
		exit 1
	}
	# The container's user is another one, and only the owner can read a directory
	# of mktemp.
	chmod -R a+rX "$MWC_TMP"
fi
[ -f "$MWC_SRC/tests/vinput.c" ] || { echo "no mwc sources in $MWC_SRC (MWC_DIR)"; exit 1; }
