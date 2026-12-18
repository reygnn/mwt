# tests/mwc-src.sh - sourced by the host side of what runs in a container
# (container.sh, oldwayland.sh, fonts.sh, redraw.sh, gles.sh, terms.sh), from
# mwt's root: MWC_SRC, mwc's sources as the container gets them.
#
# They are those of one commit of mwc, the one tests/mwc.commit names, taken
# out of the repository in MWC_DIR (../mwc, beside mwt), whatever is checked out or
# changed there. mwc moves on, and what is built from it here (vinput, and
# mwc for evil_mwc) was run with that commit; the CI checks the same one out
# (.github/workflows/check.yml). A new commit in tests/mwc.commit wants make
# evil, make oldwayland and make fonts run with it.
#
# MWC_COMMIT names another commit; MWC_COMMIT=worktree takes MWC_DIR as it
# is, for mwt against an mwc in work.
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
	# all of it or nothing: a tree cut short would be built as it is
	(set -o pipefail; git -C "$MWC_DIR" archive "$MWC_COMMIT" | tar -x -C "$MWC_SRC") || {
		echo "mwc's commit $MWC_COMMIT could not be taken out of $MWC_DIR"
		exit 1
	}
	# the container's user is another one: mktemp's directory is its owner's alone
	chmod -R a+rX "$MWC_TMP"
fi
[ -f "$MWC_SRC/tests/vinput.c" ] || { echo "no mwc sources in $MWC_SRC (MWC_DIR)"; exit 1; }
