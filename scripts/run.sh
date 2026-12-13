#!/bin/bash
# scripts/run.sh
# Run this script before launching or while Otherworld Legends is running to inject Otherworld-Legends.dll via Proton.

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

# For end user that just downloaded from Release
if [ -f "$SCRIPT_DIR/Otherworld-Legends.dll" ] && [ -f "$SCRIPT_DIR/injector.exe" ]; then
    DLL_PATH="$SCRIPT_DIR/Otherworld-Legends.dll"
    INJECTOR_EXE="$SCRIPT_DIR/injector.exe"
# For user who built from source code
elif [ -f "$SCRIPT_DIR/../build/release/Otherworld-Legends.dll" ] && [ -f "$SCRIPT_DIR/../build/release/injector.exe" ]; then
    DLL_PATH="$(cd "$SCRIPT_DIR/../build/release" && pwd)/Otherworld-Legends.dll"
    INJECTOR_EXE="$(cd "$SCRIPT_DIR/../build/release" && pwd)/injector.exe"
else
    echo "Error: Could not find Otherworld-Legends.dll and injector.exe. Please build the project or extract the release archive."
    exit 1
fi

find_game_env() {
    local pids
    pids=$(pgrep -f "Otherworld Legends\.exe" 2>/dev/null || true)
    if [ -z "$pids" ]; then
        return 1
    fi

    # Wait until the actual Wine game process (argv[0] ending in Otherworld Legends.exe) exists.
    # Launching `proton runinprefix` before `proton waitforexitandrun` starts wineserver can deadlock startup.
    local game_pid=""
    local pid argv0
    for pid in $pids; do
        [ "$pid" = "$$" ] && continue
        [ -r "/proc/$pid/cmdline" ] || continue
        argv0=$(tr '\0' '\n' < "/proc/$pid/cmdline" 2>/dev/null | head -n 1 || true)
        case "$argv0" in
            *"Otherworld Legends.exe")
                game_pid="$pid"
                break
                ;;
        esac
    done

    if [ -z "$game_pid" ]; then
        return 1
    fi

    # Extract STEAM_COMPAT_DATA_PATH and STEAM_COMPAT_TOOL_PATHS from the game or its Proton parent processes.
    local compat_data tool_paths proton_exec=""
    for pid in $game_pid $pids; do
        [ "$pid" = "$$" ] && continue
        [ -r "/proc/$pid/environ" ] || continue

        compat_data=$(tr '\0' '\n' < "/proc/$pid/environ" 2>/dev/null | grep -m1 "^STEAM_COMPAT_DATA_PATH=" | cut -d= -f2- || true)
        tool_paths=$(tr '\0' '\n' < "/proc/$pid/environ" 2>/dev/null | grep -m1 "^STEAM_COMPAT_TOOL_PATHS=" | cut -d= -f2- || true)

        if [ -n "$compat_data" ] && [ -n "$tool_paths" ]; then
            local IFS=':'
            local tool_dir
            for tool_dir in $tool_paths; do
                if [ -f "$tool_dir/proton" ]; then
                    proton_exec="$tool_dir/proton"
                    break
                fi
            done

            if [ -n "$proton_exec" ]; then
                FOUND_PID="$game_pid"
                COMPAT_DATA_PATH="$compat_data"
                PROTON_EXEC="$proton_exec"
                return 0
            fi
        fi
    done

    return 1
}

echo "Looking for Otherworld Legends.exe..."
WAITED=0
while ! find_game_env; do
    if [ "$WAITED" -eq 0 ]; then
        echo "Game is not running yet. Waiting for Otherworld Legends.exe to start via Steam/Proton..."
        WAITED=1
    fi
    sleep 1
done

echo "Game found at PID $FOUND_PID."

# Convert Linux path to Wine "Z:" path
WINE_DLL_PATH="Z:${DLL_PATH}"
WINE_DLL_PATH="${WINE_DLL_PATH//\//\\}"

echo "STEAM_COMPAT_DATA_PATH: $COMPAT_DATA_PATH"
echo "Proton Path: $PROTON_EXEC"
echo "Injecting DLL: $WINE_DLL_PATH"

export STEAM_COMPAT_DATA_PATH="$COMPAT_DATA_PATH"

# Run the injector inside the game's prefix (injector.exe waits for GameAssembly.dll / window if still loading)
"$PROTON_EXEC" runinprefix "$INJECTOR_EXE" "Otherworld Legends.exe" "$WINE_DLL_PATH"
