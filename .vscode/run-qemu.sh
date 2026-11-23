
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
# 4. Launch QEMU graphics
# --------------------------------------------------

echo "Launching QEMU graphics..."
echo "Active preset: $preset"

idf.py --preset "$preset" qemu -g
