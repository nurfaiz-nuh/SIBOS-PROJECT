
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

compile_commands=$(jq -r \
    '.configurations[] | select(.name == "ESP-IDF") | .compileCommands' \
    "$cpp_properties" | head -n 1)

if [ -z "$compile_commands" ] || [ "$compile_commands" = "null" ]; then
    echo "Error: ESP-IDF compileCommands not found."
    exit 1
fi

preset=$(basename "$(dirname "$compile_commands")")

if [[ ! "$preset" =~ ^(actual|virtual)_(first|test|last)$ ]]; then
    echo "Error: Invalid active preset: $preset"
    exit 1
fi

build_dir="build/$preset"
cache_file="$build_dir/CMakeCache.txt"
config_env="$build_dir/config.env"

if [ ! -f "$cache_file" ] || [ ! -f "$config_env" ]; then
    echo "Error: Build configuration is incomplete for $preset."
    exit 1
fi

# --------------------------------------------------
# 2. Read the configured Python interpreter
# --------------------------------------------------

python=$(sed -n 's/^PYTHON:[^=]*=//p' "$cache_file" |
    head -n 1)

if [ -z "$python" ] || [ ! -x "$python" ]; then
    echo "Error: Configured Python interpreter not found."
    exit 1
fi

# --------------------------------------------------
# 3. ESP-IDF paths
# --------------------------------------------------

IDF_PATH="${IDF_PATH:-$HOME/.espressif/v6.1/esp-idf}"

if [ ! -f "$IDF_PATH/tools/kconfig_new/prepare_kconfig_files.py" ]; then
    echo "Error: ESP-IDF Kconfig tools not found."
    exit 1
fi

sdkconfig="$build_dir/sdkconfig"
defaults="$PWD/sdkconfig_presets/sdkconfig.defaults.$preset"
output="sdkconfig_presets/sdkconfig.defaults.$preset"

if [ ! -f "$sdkconfig" ]; then
    echo "Error: $sdkconfig not found."
    exit 1
fi

mkdir -p sdkconfig_presets

# --------------------------------------------------
# 4. Prepare Kconfig source files
# --------------------------------------------------

echo "Preparing Kconfig for $preset..."

(
    cd "$build_dir"

    "$python" "$IDF_PATH/tools/kconfig_new/prepare_kconfig_files.py" \
        --list-separator=semicolon \
        --env-file "$PWD/config.env"
)
 
# --------------------------------------------------
# 5. Generate minimal configuration directly
# --------------------------------------------------

echo "Generating minimal configuration..."

temp_output=$(mktemp "${output}.XXXXXX")
trap 'rm -f "$temp_output"' EXIT

"$python" -m kconfgen \
    --list-separator=semicolon \
    --kconfig "$IDF_PATH/Kconfig" \
    --sdkconfig-rename "$IDF_PATH/sdkconfig.rename" \
    --config "$PWD/$sdkconfig" \
    --defaults "$defaults" \
    --env "IDF_MINIMAL_BUILD=n" \
    --env-file "$PWD/$config_env" \
    --dont-write-deprecated \
    --output savedefconfig "$PWD/$temp_output" \
    --env KCONFIG_REPORT_VERBOSITY=default

# --------------------------------------------------
# 6. Export
# --------------------------------------------------

mv "$temp_output" "$output"
trap - EXIT

echo "Successfully exported minimal configuration!"
echo "Preset: $preset"
echo "Output: $output"
