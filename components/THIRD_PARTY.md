# Third-party source components

These vendor source trees are included directly in the lvgl_wifi repository as ordinary directories, not Git submodules. A normal clone therefore contains the complete source required by this project.

The commit IDs identify the upstream baselines present before nested Git metadata was removed. The checked-in source may contain project-specific modifications; these are intentionally retained.

| Directory | Upstream repository | Original branch | Baseline commit |
|---|---|---|---|
| LGFX_copy/ | https://github.com/lovyan03/LovyanGFX.git | master | 3527e99d4635bd3ddce7c5c312e98f6e613f93ab |
| LVGL_copy/ | https://github.com/lvgl/lvgl.git | idf-component-pinned | 60b614c23c816ca5edc5f2840c9945eff7da0ad4 |
| espressif__esp_lvgl_port/ | https://github.com/espressif/esp-bsp.git | esp-lvgl-port | 02cd923265bb6eead1e7a9201a384556682da23c |

Keep each vendor directory license and notice files with its source. When updating a vendor library, record the new upstream baseline and summarize local patches here. The original nested Git metadata is archived separately on the development machine; those archives are not part of this repository.
