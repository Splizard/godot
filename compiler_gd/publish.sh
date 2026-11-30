#!/bin/bash
# publish.sh: makes the branch go, of HEAD with the files that SCons generates,
# which a module has to have in it to be built as it is fetched. Neither the
# working tree nor its index is changed, and nothing is pushed.
#
# The files are those of a build of the linuxbsd editor, which has to have been
# made (scons platform=linuxbsd target=editor). What is not for compiler.gd's
# build is left out, as a module has at most 500 MB of files.
set -eo pipefail
cd "$(git rev-parse --show-toplevel)"
export GIT_INDEX_FILE=$(mktemp -u)
trap 'rm -f "$GIT_INDEX_FILE"' EXIT
git read-tree HEAD
git ls-files --others --ignored --exclude-standard |
	grep '\.gen\.' |
	grep -v '^\.cache/\|\.o$\|\.a$\|\.obj$\|^editor/translations/doc_translations\.gen\.cpp' |
	git update-index --add --stdin
git rm -rq --cached --ignore-unmatch -- \
	.github doc misc/dist tests/data platform/android/java platform/web/js \
	modules/mono/glue/GodotSharp modules/mono/editor/GodotTools \
	thirdparty/swappy-frame-pacing thirdparty/metal-cpp thirdparty/d3d12ma thirdparty/directx_headers
commit=$(git commit-tree "$(git write-tree)" -p HEAD -m "compiler.gd: the files that SCons generates, for the module to be built as it is fetched")
git update-ref refs/heads/go "$commit"
echo "$commit"
