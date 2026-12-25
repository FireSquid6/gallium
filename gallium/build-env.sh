# shellcheck shell=bash
# Source in a dedicated build subshell, not in the SSH client shell.
export GALLIUM_ROOT=${GALLIUM_ROOT:-$HOME/gallium-build}
if [[ $GALLIUM_ROOT != /* || $GALLIUM_ROOT == *[[:space:]:]* ]]; then
  echo 'Use an absolute GALLIUM_ROOT without whitespace or colons' >&2
  return 1
fi
umask 077
export XDG_CACHE_HOME=$GALLIUM_ROOT/cache
export HOME=$XDG_CACHE_HOME/home TMPDIR=$GALLIUM_ROOT/tmp
unset GIT_CACHE_PATH  # Shallow sync, no full-history mirrors.
export CIPD_CACHE_DIR=$XDG_CACHE_HOME/cipd
export VPYTHON_VIRTUALENV_ROOT=$XDG_CACHE_HOME/vpython
export XDG_CONFIG_HOME=$HOME/.config XDG_DATA_HOME=$HOME/.local/share
export TMP=$TMPDIR TEMP=$TMPDIR DEPOT_TOOLS_UPDATE=0
export PATH=$GALLIUM_ROOT/workspace/depot_tools:$PATH
mkdir -p "$HOME" "$TMPDIR" "$CIPD_CACHE_DIR" "$GALLIUM_ROOT/workspace"
