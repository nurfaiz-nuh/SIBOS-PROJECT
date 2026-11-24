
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
# 2. Activate ESP-IDF v6.1 environment
# --------------------------------------------------

IDF_ACTIVATE="/home/profe_yotta/.espressif/tools/activate_idf_v6.1.sh"

if [ ! -f "$IDF_ACTIVATE" ]; then
    echo "Error: ESP-IDF activation script not found:"
    echo "$IDF_ACTIVATE"
    exit 1
fi

echo "Activating ESP-IDF v6.1..."

# The EIM activation script was not designed around set -u.
# Temporarily disable nounset while sourcing it.
set +u
. "$IDF_ACTIVATE"
set -u

if [ -z "${IDF_PATH:-}" ] || [ ! -f "$IDF_PATH/tools/idf.py" ]; then
    echo "Error: ESP-IDF v6.1 environment was not activated correctly."
    exit 1
fi

echo "ESP-IDF version: ${IDF_VERSION:-unknown}"
echo "ESP-IDF path: $IDF_PATH"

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
        echo "Error: $bridge_python not found."
        echo "Create the venv and install tools/requirements-qemu-mouse.txt first."
        exit 1
    fi

    if [[ -z "${DISPLAY:-}" ]]; then
        echo "Error: DISPLAY is not set."
        echo "Run this launcher from a WSLg-enabled Debian terminal."
        exit 1
    fi

    if ! command -v xdotool >/dev/null 2>&1; then
        echo "Error: xdotool is required."
        echo "Install it with: sudo apt install xdotool"
        exit 1
    fi

    if ! "$bridge_python" -c 'import pynput' >/dev/null 2>&1; then
        echo "Error: pynput is missing from .venv."
        echo "Run: .venv/bin/pip install -r tools/requirements-qemu-mouse.txt"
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

# QEMU's ESP32-S3 machine maps its second serial backend
# (serial_hd(1)) to UART1.
#
# UART1 is exposed to the host mouse bridge on localhost:5556.
# The bridge retries until this port becomes available.

echo "Launching QEMU graphics with UART1 mouse bridge on TCP port 5556..."
echo "Active preset: --> $preset <--"

idf.py --preset "$preset" qemu -g \
    --qemu-extra-args="-serial tcp::5556,server,nowait"
