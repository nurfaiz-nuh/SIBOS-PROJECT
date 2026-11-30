# LVGL display subsystem

The LVGL-specific UI and display-port components are grouped under this folder:

- lvgl_ui/ — application screens, widgets, and the configuration UI.
- lvgl_graphics/ — the physical/QEMU display port, LVGL buffer setup, and the
  ESP32-S3 software-draw SIMD shim/assembly integration.

Both nested directories are registered as ESP-IDF components by the project's
top-level CMakeLists.txt through EXTRA_COMPONENT_DIRS.
