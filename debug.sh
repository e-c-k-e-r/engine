#!/bin/bash
cd bin
ARCH=$(cat ./exe/default/arch)
CC=$(cat ./exe/default/cc)
RENDERER=$(cat ./exe/default/renderer 2>/dev/null)

# as program.sh: the binary with every renderer built in is told which to use
NAME=./exe/program.${ARCH}.${CC}
LIBS="$(pwd)/exe/lib/${ARCH}/${CC}/"
ARGS=()
if [ -f "${NAME}" ] || [ -f "${NAME}.exe" ]; then
	[ -n "${RENDERER}" ] && ARGS=(--renderer "${RENDERER}")
else
	NAME=${NAME}.${RENDERER}
	LIBS="$(pwd)/exe/lib/${ARCH}/${CC}/${RENDERER}/:${LIBS}"
fi
[ -f "${NAME}.exe" ] && NAME="${NAME}.exe"

export PATH="$(pwd)/exe/lib/${ARCH}/:${LIBS}:${PATH}"
export LD_LIBRARY_PATH="$(pwd)/exe/lib/${ARCH}/:${LIBS}:${LD_LIBRARY_PATH}"

gdb -ex 'break abort' --args ${NAME} "${ARGS[@]}"
