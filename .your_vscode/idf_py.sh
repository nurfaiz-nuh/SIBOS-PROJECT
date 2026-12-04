source /path/to/.espressif/v6.1/esp-idf/export.sh

export IDF_PYTHON_ENV_PATH=/path/to/.espressif/tools/python/v6.1/venv
export PYTHON=/path/to/.espressif/tools/python/v6.1/venv/bin/python
export PATH=/path/to/.espressif/tools/python/v6.1/venv/bin:$PATH

echo "ESP-IDF environment loaded successfully with python!"
echo "(not python3)"