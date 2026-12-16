#!/bin/bash
cd bin

ARCH=$(cat ./exe/default/arch)
CC=$(cat ./exe/default/cc)
RENDERER=$(cat ./exe/default/renderer 2>/dev/null)

# the binary with every renderer built in is told which to use; a build of one renderer alone is named for it, and its libraries are its own
NAME=./exe/program.${ARCH}.${CC}
LIBS="$(pwd)/exe/lib/${ARCH}/${CC}/"
if [ -f "${NAME}" ] || [ -f "${NAME}.exe" ]; then
	[ -n "${RENDERER}" ] && set -- --renderer "${RENDERER}" "$@"
else
	NAME=${NAME}.${RENDERER}
	LIBS="$(pwd)/exe/lib/${ARCH}/${CC}/${RENDERER}/:${LIBS}"
fi

export PATH="$(pwd)/exe/lib/${ARCH}/:${LIBS}:${PATH}"
export LD_LIBRARY_PATH="$(pwd)/exe/lib/${ARCH}/:${LIBS}:${LD_LIBRARY_PATH}"

echo PATH: ${PATH}
# Windows builds carry a .exe suffix; platform builds (e.g. Linux) do not
[ -f "${NAME}.exe" ] && NAME="${NAME}.exe"
echo Executing ${NAME} $@
${NAME} $@
status=$?
# (Windows: what is left of it; its own status either way)
command -v tskill > /dev/null && tskill program
exit ${status}
