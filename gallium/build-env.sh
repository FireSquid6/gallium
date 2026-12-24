# Source in a dedicated Bash subshell on desktop, not in the SSH client shell.
export GALLIUM_ROOT=/data/gallium
mountpoint -q /data || { echo '/data not mounted' >&2; return 1; }
export XDG_CACHE_HOME=$GALLIUM_ROOT/cache
export HOME=$XDG_CACHE_HOME/home TMPDIR=$GALLIUM_ROOT/tmp
export GIT_CACHE_PATH=$XDG_CACHE_HOME/git CIPD_CACHE_DIR=$XDG_CACHE_HOME/cipd
export VPYTHON_VIRTUALENV_ROOT=$XDG_CACHE_HOME/vpython
export XDG_CONFIG_HOME=$HOME/.config XDG_DATA_HOME=$HOME/.local/share
export TMP=$TMPDIR TEMP=$TMPDIR DEPOT_TOOLS_UPDATE=0
export PATH=$GALLIUM_ROOT/workspace/depot_tools:$PATH
mkdir -p "$HOME" "$TMPDIR" "$GIT_CACHE_PATH" "$CIPD_CACHE_DIR" "$GALLIUM_ROOT/workspace"
