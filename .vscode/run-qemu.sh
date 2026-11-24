#!/usr/bin/env bash
set -euo pipefail

# --------------------------------------------------
# 1. Detect active preset from c_cpp_properties.json
# --------------------------------------------------

cpp_properties=".vscode/c_cpp_properties.json"

if [ ! -f "$cpp_properties" ]; then
    echo "Error: $cpp_properties not found."
    exit 1
fi

if ! command -v jq >/dev/null 2>&1; then
    echo "Error: jq is required. Install it with: sudo apt install jq"
    exit 1
fi

compile_commands=$(jq -r \
    '.configurations[] | select(.name == "ESP-IDF") | .compileCommands' \
    "$cpp_properties" | head -n 1)

if [ -z "$compile_commands" ] || [ "$compile_commands" = "null" ]; then
    echo "Error: ESP-IDF compileCommands not found."
    exit 1
fi

# Extract preset directory name
preset=$(basename "$(dirname "$compile_commands")")

if [[ ! "$preset" =~ ^(actual|virtual)_(first|test|last)$ ]]; then
    echo "Error: Invalid preset detected: $preset"
    exit 1
fi

build_dir="build/$preset"

echo "Launching ESP-IDF QEMU graphics..."
echo "Active preset: $preset"
echo "Build directory: $build_dir"

# --------------------------------------------------
# 2. Load ESP-IDF environment
# --------------------------------------------------

IDF_PATH="${IDF_PATH:-$HOME/.espressif/v6.1/esp-idf}"

if [ ! -f "$IDF_PATH/export.sh" ]; then
    echo "Error: ESP-IDF export.sh not found."
    exit 1
fi

source "$IDF_PATH/export.sh"

# --------------------------------------------------
# 3. Configure selected preset if necessary
# --------------------------------------------------

if [ ! -f "$build_dir/CMakeCache.txt" ]; then
    echo "Build configuration missing."
    echo "Configuring preset: $preset..."

    idf.py --preset "$preset" reconfigure
fi

# --------------------------------------------------
# 4. Start the host mouse bridge for virtual presets
# --------------------------------------------------

bridge_pid=""
cleanup_mouse_bridge() {
    if [[ -n "$bridge_pid" ]] && kill -0 "$bridge_pid" 2>/dev/null; then
        echo "Stopping QEMU mouse bridge..."
        kill "$bridge_pid" 2>/dev/null || true
        wait "$bridge_pid" 2>/dev/null || true
    fi
}

if [[ "$preset" == virtual_* ]]; then
    bridge_python=".venv/bin/python"

    if [[ ! -x "$bridge_python" ]]; then
        echo "Error: $bridge_python not found. Create the venv and install tools/requirements-qemu-mouse.txt first."
        exit 1
    fi
    if [[ -z "${DISPLAY:-}" ]]; then
        echo "Error: DISPLAY is not set. Run this launcher from a WSLg-enabled Debian terminal."
        exit 1
    fi
    if ! command -v xdotool >/dev/null 2>&1; then
        echo "Error: xdotool is required. Install it with: sudo apt install xdotool"
        exit 1
    fi
    if ! "$bridge_python" -c 'import pynput' >/dev/null 2>&1; then
        echo "Error: pynput is missing from .venv. Run: .venv/bin/pip install -r tools/requirements-qemu-mouse.txt"
        exit 1
    fi

    echo "Starting QEMU mouse bridge in the background..."
    "$bridge_python" tools/qemu_mouse_bridge.py &
    bridge_pid=$!
    trap cleanup_mouse_bridge EXIT
fi

# --------------------------------------------------
# 5. Launch QEMU graphics
# --------------------------------------------------

# QEMU's ESP32-S3 machine maps its second serial backend (serial_hd(1)) to
# UART1. Keep UART0 attached to the normal monitor and expose UART1 to the
# host mouse bridge on localhost:5556. The bridge retries until this port is
# available, so it is safe to start the bridge immediately before QEMU.
echo "Launching QEMU graphics with UART1 mouse bridge on TCP port 5556..."
echo "Active preset: --> $preset <--"
idf.py --preset "$preset" qemu -g \
    --qemu-extra-args="-serial tcp::5556,server,nowait"
