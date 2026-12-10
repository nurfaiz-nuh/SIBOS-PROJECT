# Additional LVGL demos

This directory contains the locally integrated extension demos that accompany `LVGL_copy`. The source tree is retained separately from LVGL's upstream `demos/` directory so that upstream demos and project-added demos remain easy to distinguish.

## Available demos

Each demo is optional and controlled from the ESP-IDF configuration menu under **External LVGL demos**:

- Flex Layout
- Transform
- Scroll
- Multilang
- E-bike
- High Resolution
- Smartwatch

All options default to disabled. Kconfig only exposes a demo option when its required LVGL features and fonts are already enabled under the LVGL configuration. Enable LV_BUILD_DEMOS and the required LVGL features (including LV_USE_IMGFONT for Multilang) first, then enable the demo. The High Resolution demo additionally requires a configured LVGL filesystem drive letter and is intended for displays of at least 800x480; it is not suitable for the project's current 320x240 display.

## ESP-IDF integration

These sources are compiled into the existing `LVGL_copy` component. `../Kconfig.projbuild` loads this directory's `Kconfig`, and `env_support/cmake/esp.cmake` includes this directory's CMake source collector. There is no separate ESP-IDF component, managed-component dependency, or `idf_component.yml` for the extension.

The public extension header is `lv_demos_ext.h`; the demo declarations are also available from `src/lv_demos.h`. Include the public header from application code and call the selected demo's `lv_demo_*()` entry point after LVGL has been initialized.

## Origin and maintenance

Integrated from the LVGL demos extension source tree at https://github.com/lvgl/lv_demos. Original source files, assets, generated C files, helper scripts, and upstream documentation are retained. Project-specific build integration lives in this directory's `CMakeLists.txt` and in the parent LVGL component's ESP-IDF integration files.
