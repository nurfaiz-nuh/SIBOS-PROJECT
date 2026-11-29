# common

Shared definitions used across project components.

Currently owns:

- `include/board_config.h`: single source of truth for the ESP32-S3 (Goouuu Tech N16R8) board pin map.

Keep cross-component, hardware-independent types and small shared helpers here.
Feature-specific code should remain in its owning component.
